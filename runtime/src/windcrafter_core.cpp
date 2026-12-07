#include "windcrafter/core.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <thread>
#include <utility>

namespace windcrafter {
namespace {

constexpr std::array<std::uint8_t, 8> kMagic{'W', 'C', 'H', 'D', 'S', 'A', 'V', 'E'};
constexpr std::size_t kMaxIdBytes = 128;
constexpr std::uint32_t kMaxScenes = 8192;
std::atomic<std::uint64_t> g_temp_serial{0};

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > kMaxIdBytes || id.find('\0') != std::string::npos) return false;
    for (std::size_t i = 0; i < id.size();) {
        const auto lead = static_cast<std::uint8_t>(id[i]);
        if (lead < 0x80) {
            ++i;
            continue;
        }
        unsigned count = 0;
        std::uint32_t codepoint = 0;
        if ((lead & 0xe0) == 0xc0) count = 2, codepoint = lead & 0x1f;
        else if ((lead & 0xf0) == 0xe0) count = 3, codepoint = lead & 0x0f;
        else if ((lead & 0xf8) == 0xf0) count = 4, codepoint = lead & 0x07;
        else return false;
        if (i + count > id.size()) return false;
        for (unsigned j = 1; j < count; ++j) {
            const auto next = static_cast<std::uint8_t>(id[i + j]);
            if ((next & 0xc0) != 0x80) return false;
            codepoint = (codepoint << 6) | (next & 0x3f);
        }
        if ((count == 2 && codepoint < 0x80) || (count == 3 && codepoint < 0x800) ||
            (count == 4 && codepoint < 0x10000) || codepoint > 0x10ffff ||
            (codepoint >= 0xd800 && codepoint <= 0xdfff)) return false;
        i += count;
    }
    return true;
}

bool valid_scene(const SceneIdentity& scene) {
    return valid_id(scene.host) && valid_id(scene.save) && valid_id(scene.scene);
}

std::int32_t floor_div_16(std::int32_t value) {
    const std::int64_t wide = value;
    return static_cast<std::int32_t>(wide >= 0 ? wide / 16 : -((-wide + 15) / 16));
}

Chunk chunk_for(Cell cell) {
    return {floor_div_16(cell.x), floor_div_16(cell.y), floor_div_16(cell.z)};
}

void append_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

std::uint32_t crc32(const std::uint8_t* data, std::size_t size) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

class Reader {
public:
    explicit Reader(const std::vector<std::uint8_t>& bytes) : bytes_(bytes) {}

    bool take(void* destination, std::size_t size) {
        if (size > bytes_.size() - offset_) return false;
        auto* out = static_cast<std::uint8_t*>(destination);
        for (std::size_t i = 0; i < size; ++i) out[i] = bytes_[offset_ + i];
        offset_ += size;
        return true;
    }
    bool u16(std::uint16_t& value) {
        std::uint8_t b[2];
        if (!take(b, sizeof b)) return false;
        value = static_cast<std::uint16_t>(b[0] | (std::uint16_t(b[1]) << 8));
        return true;
    }
    bool u32(std::uint32_t& value) {
        std::uint8_t b[4];
        if (!take(b, sizeof b)) return false;
        value = std::uint32_t(b[0]) | (std::uint32_t(b[1]) << 8) |
                (std::uint32_t(b[2]) << 16) | (std::uint32_t(b[3]) << 24);
        return true;
    }
    bool string(std::string& value) {
        std::uint16_t size = 0;
        if (!u16(size) || size == 0 || size > kMaxIdBytes || size > bytes_.size() - offset_)
            return false;
        value.assign(reinterpret_cast<const char*>(bytes_.data() + offset_), size);
        offset_ += size;
        return value.find('\0') == std::string::npos;
    }
    std::size_t offset() const { return offset_; }

private:
    const std::vector<std::uint8_t>& bytes_;
    std::size_t offset_ = 0;
};

void append_string(std::vector<std::uint8_t>& out, const std::string& value) {
    append_u16(out, static_cast<std::uint16_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

} // namespace

bool supports_block_building(const HostDescriptor& host) {
    return host.abi_version == kCoreAbiVersion && host.struct_size >= sizeof(HostDescriptor) &&
           (host.capabilities & kBlockBuildingCapabilities) == kBlockBuildingCapabilities;
}

bool valid(const CoordinateFrame& frame) {
    if (!std::isfinite(frame.host_origin.x) || !std::isfinite(frame.host_origin.y) ||
        !std::isfinite(frame.host_origin.z) || !std::isfinite(frame.host_units_per_block) ||
        frame.host_units_per_block <= 0)
        return false;
    std::array<bool, 3> used{};
    for (unsigned i = 0; i < 3; ++i) {
        if (frame.axes[i] < 0 || frame.axes[i] > 2 || used[frame.axes[i]]) return false;
        if (frame.signs[i] != -1 && frame.signs[i] != 1) return false;
        used[frame.axes[i]] = true;
    }
    return true;
}

std::optional<Cell> world_to_cell(const CoordinateFrame& frame, Vec3 position) {
    if (!valid(frame) || !std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(position.z))
        return std::nullopt;
    const std::array<double, 3> host{position.x - frame.host_origin.x,
                                    position.y - frame.host_origin.y,
                                    position.z - frame.host_origin.z};
    std::array<std::int32_t, 3> cell{};
    const std::array<std::int32_t, 3> block_origin{frame.block_origin.x,
                                                  frame.block_origin.y,
                                                  frame.block_origin.z};
    for (unsigned axis = 0; axis < 3; ++axis) {
        const double blocks = std::floor((host[frame.axes[axis]] * frame.signs[axis]) /
                                         frame.host_units_per_block);
        const double value = blocks + block_origin[axis];
        if (!std::isfinite(value) || value < std::numeric_limits<std::int32_t>::min() ||
            value > std::numeric_limits<std::int32_t>::max())
            return std::nullopt;
        cell[axis] = static_cast<std::int32_t>(value);
    }
    return Cell{cell[0], cell[1], cell[2]};
}

bool WorldStore::place(const SceneIdentity& scene, Cell cell, const std::string& block_id) {
    if (!valid_scene(scene) || !valid_id(block_id)) return false;
    auto& scene_blocks = blocks_[scene];
    const auto existing = scene_blocks.find(cell);
    if (existing != scene_blocks.end()) {
        if (existing->second != block_id) {
            existing->second = block_id;
            dirty_.insert({scene, chunk_for(cell)});
        }
        return true;
    }
    if (block_count_ >= kMaxSavedBlocks) {
        if (scene_blocks.empty()) blocks_.erase(scene);
        return false;
    }
    scene_blocks.emplace(cell, block_id);
    ++block_count_;
    dirty_.insert({scene, chunk_for(cell)});
    return true;
}

bool WorldStore::remove(const SceneIdentity& scene, Cell cell) {
    auto scene_it = blocks_.find(scene);
    if (scene_it == blocks_.end()) return false;
    if (scene_it->second.erase(cell) == 0) return false;
    --block_count_;
    dirty_.insert({scene, chunk_for(cell)});
    if (scene_it->second.empty()) blocks_.erase(scene_it);
    return true;
}

std::optional<std::string> WorldStore::get(const SceneIdentity& scene, Cell cell) const {
    const auto scene_it = blocks_.find(scene);
    if (scene_it == blocks_.end()) return std::nullopt;
    const auto block_it = scene_it->second.find(cell);
    if (block_it == scene_it->second.end()) return std::nullopt;
    return block_it->second;
}

std::vector<BlockPlacement> WorldStore::placements(const SceneIdentity& scene) const {
    std::vector<BlockPlacement> result;
    const auto found = blocks_.find(scene);
    if (found == blocks_.end()) return result;
    result.reserve(found->second.size());
    for (const auto& [cell, id] : found->second) result.push_back({cell, id});
    return result;
}

std::vector<DirtyRegion> WorldStore::take_dirty_regions() {
    std::vector<DirtyRegion> result(dirty_.begin(), dirty_.end());
    dirty_.clear();
    return result;
}

std::vector<std::uint8_t> WorldStore::encode() const {
    if (blocks_.size() > kMaxScenes || block_count() > kMaxSavedBlocks) return {};
    std::vector<std::uint8_t> out;
    out.reserve(32 + block_count() * 16);
    out.insert(out.end(), kMagic.begin(), kMagic.end());
    append_u16(out, kSaveVersion);
    append_u32(out, static_cast<std::uint32_t>(blocks_.size()));
    for (const auto& [scene, blocks] : blocks_) {
        if (!valid_scene(scene) || blocks.size() > kMaxSavedBlocks) return {};
        append_string(out, scene.host);
        append_string(out, scene.save);
        append_string(out, scene.scene);
        append_u32(out, static_cast<std::uint32_t>(blocks.size()));
        for (const auto& [cell, block_id] : blocks) {
            if (!valid_id(block_id)) return {};
            append_u32(out, static_cast<std::uint32_t>(cell.x));
            append_u32(out, static_cast<std::uint32_t>(cell.y));
            append_u32(out, static_cast<std::uint32_t>(cell.z));
            append_string(out, block_id);
            if (out.size() + sizeof(std::uint32_t) > kMaxSaveBytes) return {};
        }
    }
    append_u32(out, crc32(out.data(), out.size()));
    return out.size() <= kMaxSaveBytes ? out : std::vector<std::uint8_t>{};
}

std::optional<WorldStore> WorldStore::decode(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() < kMagic.size() + 2 + 4 + 4 || bytes.size() > kMaxSaveBytes)
        return std::nullopt;
    const std::size_t checksum_offset = bytes.size() - sizeof(std::uint32_t);
    const std::uint32_t saved_checksum = std::uint32_t(bytes[checksum_offset]) |
                                         (std::uint32_t(bytes[checksum_offset + 1]) << 8) |
                                         (std::uint32_t(bytes[checksum_offset + 2]) << 16) |
                                         (std::uint32_t(bytes[checksum_offset + 3]) << 24);
    if (saved_checksum != crc32(bytes.data(), checksum_offset))
        return std::nullopt;

    Reader reader(bytes);
    std::array<std::uint8_t, 8> magic{};
    std::uint16_t version = 0;
    std::uint32_t scene_count = 0;
    if (!reader.take(magic.data(), magic.size()) || magic != kMagic || !reader.u16(version) ||
        (version != 1 && version != kSaveVersion) || !reader.u32(scene_count) || scene_count > kMaxScenes)
        return std::nullopt;

    WorldStore result;
    std::uint64_t total_blocks = 0;
    for (std::uint32_t i = 0; i < scene_count; ++i) {
        SceneIdentity scene;
        std::uint32_t count = 0;
        if (!reader.string(scene.host) || !reader.string(scene.save) || !reader.string(scene.scene) ||
            !valid_scene(scene) || !reader.u32(count))
            return std::nullopt;
        total_blocks += count;
        if (total_blocks > kMaxSavedBlocks || result.blocks_.count(scene) != 0)
            return std::nullopt;
        auto& blocks = result.blocks_[scene];
        for (std::uint32_t j = 0; j < count; ++j) {
            std::uint32_t x = 0, y = 0, z = 0;
            if (!reader.u32(x) || !reader.u32(y) || !reader.u32(z))
                return std::nullopt;
            std::string block_id;
            if (version == 1) {
                std::uint32_t legacy_state = 0;
                if (!reader.u32(legacy_state) || legacy_state == 0) return std::nullopt;
                block_id = "windcrafter:legacy/" + std::to_string(legacy_state);
            } else if (!reader.string(block_id) || !valid_id(block_id)) {
                return std::nullopt;
            }
            Cell cell{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                      static_cast<std::int32_t>(z)};
            if (!blocks.emplace(cell, std::move(block_id)).second) return std::nullopt;
            ++result.block_count_;
        }
        if (blocks.empty()) result.blocks_.erase(scene);
    }
    if (reader.offset() != checksum_offset) return std::nullopt;
    return result;
}

bool WorldStore::save_atomic(const std::filesystem::path& destination) const {
    const auto bytes = encode();
    if (bytes.empty() || destination.empty()) return false;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto serial = g_temp_serial.fetch_add(1, std::memory_order_relaxed);
    const auto temp = destination.string() + ".tmp-" + std::to_string(stamp) + "-" +
                      std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + "-" +
                      std::to_string(serial);
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        file.flush();
        if (!file) {
            file.close();
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return false;
        }
    }
    std::error_code error;
    std::filesystem::rename(temp, destination, error);
    if (!error) return true;
    std::filesystem::remove(temp, error);
    return false;
}

std::optional<WorldStore> WorldStore::load(const std::filesystem::path& source) {
    std::error_code error;
    const auto size = std::filesystem::file_size(source, error);
    if (error || size > kMaxSaveBytes || size < kMagic.size() + 2 + 4 + 4) return std::nullopt;
    std::ifstream file(source, std::ios::binary);
    if (!file) return std::nullopt;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file || file.peek() != std::ifstream::traits_type::eof()) return std::nullopt;
    return decode(bytes);
}

BlockMesh build_chunk_mesh(const WorldStore& world, const SceneIdentity& scene, Chunk chunk,
                          const std::vector<BlockTextures>& palette) {
    static constexpr Cell offsets[] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0},
                                       {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    static constexpr float normals[][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0},
                                           {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    // Face corners are counter-clockwise when viewed from outside. Their UVs follow the same order.
    static constexpr float corners[][4][3] = {
        {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}}, // -X
        {{1, 0, 1}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}}, // +X
        {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}, // -Y
        {{0, 1, 1}, {1, 1, 1}, {1, 1, 0}, {0, 1, 0}}, // +Y
        {{1, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1, 1, 0}}, // -Z
        {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}}, // +Z
    };
    static constexpr float uv[][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const std::int64_t base_x = static_cast<std::int64_t>(chunk.x) * 16;
    const std::int64_t base_y = static_cast<std::int64_t>(chunk.y) * 16;
    const std::int64_t base_z = static_cast<std::int64_t>(chunk.z) * 16;
    std::map<std::string, const BlockTextures*> materials;
    for (const auto& item : palette)
        if (valid_id(item.id)) materials.emplace(item.id, &item);

    BlockMesh opaque_mesh;
    BlockMesh translucent_mesh;
    const auto append_face = [&](BlockMesh& target, const float* normal, const float face_corners[4][3],
                                 const std::int64_t local[3], const std::string& texture,
                                 std::uint32_t tint, bool translucent) {
        if (texture.empty()) return;
        const std::uint32_t first_vertex = static_cast<std::uint32_t>(target.vertices.size());
        for (unsigned corner = 0; corner < 4; ++corner) {
            MeshVertex vertex;
            for (unsigned axis = 0; axis < 3; ++axis) {
                vertex.position[axis] = static_cast<float>(local[axis] + face_corners[corner][axis]);
                vertex.normal[axis] = normal[axis];
            }
            vertex.uv[0] = uv[corner][0];
            vertex.uv[1] = uv[corner][1];
            vertex.tint_rgba[0] = static_cast<std::uint8_t>(tint >> 24);
            vertex.tint_rgba[1] = static_cast<std::uint8_t>(tint >> 16);
            vertex.tint_rgba[2] = static_cast<std::uint8_t>(tint >> 8);
            vertex.tint_rgba[3] = static_cast<std::uint8_t>(tint);
            target.vertices.push_back(vertex);
        }
        const std::uint32_t first_index = static_cast<std::uint32_t>(target.indices.size());
        target.indices.insert(target.indices.end(), {first_vertex, first_vertex + 1, first_vertex + 2,
                                                      first_vertex, first_vertex + 2, first_vertex + 3});
        if (target.batches.empty() || target.batches.back().texture != texture ||
            target.batches.back().tint_rgba != tint || target.batches.back().translucent != translucent)
            target.batches.push_back({texture, first_index, 6, tint, translucent});
        else
            target.batches.back().index_count += 6;
    };
    const auto in_chunk = [&](Cell cell) {
        return floor_div_16(cell.x) == chunk.x && floor_div_16(cell.y) == chunk.y &&
               floor_div_16(cell.z) == chunk.z;
    };
    for (const BlockPlacement& block : world.placements(scene)) {
        if (!in_chunk(block.cell)) continue;
        const auto material = materials.find(block.id);
        if (material == materials.end()) continue;
        const std::int64_t local[3] = {static_cast<std::int64_t>(block.cell.x) - base_x,
                                      static_cast<std::int64_t>(block.cell.y) - base_y,
                                      static_cast<std::int64_t>(block.cell.z) - base_z};
        for (unsigned face = 0; face < 6; ++face) {
            const std::int64_t neighbor_values[3] = {
                static_cast<std::int64_t>(block.cell.x) + offsets[face].x,
                static_cast<std::int64_t>(block.cell.y) + offsets[face].y,
                static_cast<std::int64_t>(block.cell.z) + offsets[face].z,
            };
            bool neighbor_in_range = true;
            for (std::int64_t value : neighbor_values)
                neighbor_in_range &= value >= std::numeric_limits<std::int32_t>::min() &&
                                     value <= std::numeric_limits<std::int32_t>::max();
            if (neighbor_in_range) {
                const Cell neighbor{static_cast<std::int32_t>(neighbor_values[0]),
                                    static_cast<std::int32_t>(neighbor_values[1]),
                                    static_cast<std::int32_t>(neighbor_values[2])};
                if (const auto adjacent = world.get(scene, neighbor)) {
                    const auto adjacent_material = materials.find(*adjacent);
                    if (adjacent_material != materials.end() && adjacent_material->second->occludes_neighbors)
                        continue;
                }
            }
            const std::string& texture = face == static_cast<unsigned>(Face::PosY) ? material->second->top :
                                         face == static_cast<unsigned>(Face::NegY) ? material->second->bottom :
                                                                                     material->second->side;
            const std::uint32_t tint = face == static_cast<unsigned>(Face::PosY) ?
                                       material->second->top_tint_rgba : 0xffffffffu;
            append_face(opaque_mesh, normals[face], corners[face], local, texture, tint, false);
            if (face != static_cast<unsigned>(Face::PosY) && face != static_cast<unsigned>(Face::NegY))
                append_face(translucent_mesh, normals[face], corners[face], local,
                            material->second->side_overlay, material->second->overlay_tint_rgba, true);
        }
    }

    BlockMesh mesh;
    const auto append_mesh = [&](const BlockMesh& source) {
        const std::uint32_t vertex_base = static_cast<std::uint32_t>(mesh.vertices.size());
        const std::uint32_t index_base = static_cast<std::uint32_t>(mesh.indices.size());
        mesh.vertices.insert(mesh.vertices.end(), source.vertices.begin(), source.vertices.end());
        for (std::uint32_t index : source.indices) mesh.indices.push_back(vertex_base + index);
        for (const MeshBatch& batch : source.batches) {
            MeshBatch copy = batch;
            copy.first_index += index_base;
            mesh.batches.push_back(std::move(copy));
        }
    };
    append_mesh(opaque_mesh);
    append_mesh(translucent_mesh);
    return mesh;
}

std::optional<RayHit> raycast_blocks(const WorldStore& world, const SceneIdentity& scene,
                                    Vec3 origin, Vec3 direction, double max_distance) {
    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z) ||
        !std::isfinite(direction.x) || !std::isfinite(direction.y) || !std::isfinite(direction.z) ||
        !std::isfinite(max_distance) || max_distance < 0)
        return std::nullopt;
    const double length = std::hypot(direction.x, std::hypot(direction.y, direction.z));
    if (!std::isfinite(length) || length == 0) return std::nullopt;
    direction.x /= length;
    direction.y /= length;
    direction.z /= length;
    const double start[] = {origin.x, origin.y, origin.z};
    const double delta[] = {direction.x, direction.y, direction.z};
    std::int32_t position[3]{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        const double cell = std::floor(start[axis]);
        if (cell < std::numeric_limits<std::int32_t>::min() ||
            cell > std::numeric_limits<std::int32_t>::max()) return std::nullopt;
        position[axis] = static_cast<std::int32_t>(cell);
    }
    Cell cell{position[0], position[1], position[2]};
    if (const auto state = world.get(scene, cell)) return RayHit{cell, {}, 0};
    const int step[3] = {(delta[0] > 0) - (delta[0] < 0),
                         (delta[1] > 0) - (delta[1] < 0),
                         (delta[2] > 0) - (delta[2] < 0)};
    double t_delta[3]{};
    double t_max[3]{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        if (step[axis] == 0) {
            t_delta[axis] = t_max[axis] = std::numeric_limits<double>::infinity();
        } else {
            t_delta[axis] = std::abs(1.0 / delta[axis]);
            const double boundary = static_cast<double>(static_cast<std::int64_t>(position[axis]) +
                                                        (step[axis] > 0 ? 1 : 0));
            t_max[axis] = std::max(0.0, (boundary - start[axis]) / delta[axis]);
        }
    }
    while (true) {
        const double distance = std::min(t_max[0], std::min(t_max[1], t_max[2]));
        if (!std::isfinite(distance) || distance > max_distance) return std::nullopt;
        const double tie = std::max(1.0, distance) * 1e-12;
        unsigned normal_axis = 0;
        while (normal_axis < 2 && t_max[normal_axis] > distance + tie) ++normal_axis;
        Cell normal{};
        bool stepped = false;
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (std::abs(t_max[axis] - distance) > tie) continue;
            stepped = true;
            if ((step[axis] > 0 && position[axis] == std::numeric_limits<std::int32_t>::max()) ||
                (step[axis] < 0 && position[axis] == std::numeric_limits<std::int32_t>::min()))
                return std::nullopt;
            position[axis] += step[axis];
            t_max[axis] += t_delta[axis];
            if (axis == normal_axis) {
                const int out = -step[axis];
                if (axis == 0) normal.x = out;
                else if (axis == 1) normal.y = out;
                else normal.z = out;
            }
        }
        if (!stepped) return std::nullopt;
        cell = {position[0], position[1], position[2]};
        if (world.get(scene, cell)) return RayHit{cell, normal, distance};
    }
}

std::optional<RayHit> raycast_world_blocks(const WorldStore& world, const SceneIdentity& scene,
                                           const CoordinateFrame& frame, Vec3 host_origin,
                                           Vec3 host_direction, double max_host_distance) {
    if (!valid(frame) || !std::isfinite(max_host_distance) || max_host_distance < 0 ||
        !std::isfinite(host_origin.x) || !std::isfinite(host_origin.y) || !std::isfinite(host_origin.z) ||
        !std::isfinite(host_direction.x) || !std::isfinite(host_direction.y) || !std::isfinite(host_direction.z))
        return std::nullopt;
    const std::array<double, 3> relative{host_origin.x - frame.host_origin.x,
                                         host_origin.y - frame.host_origin.y,
                                         host_origin.z - frame.host_origin.z};
    const std::array<double, 3> direction{host_direction.x, host_direction.y, host_direction.z};
    const std::array<std::int32_t, 3> cell_origin{frame.block_origin.x,
                                                  frame.block_origin.y,
                                                  frame.block_origin.z};
    Vec3 block_origin{}, block_direction{};
    double* origins[3] = {&block_origin.x, &block_origin.y, &block_origin.z};
    double* directions[3] = {&block_direction.x, &block_direction.y, &block_direction.z};
    for (unsigned axis = 0; axis < 3; ++axis) {
        *origins[axis] = static_cast<double>(cell_origin[axis]) +
            relative[frame.axes[axis]] * frame.signs[axis] / frame.host_units_per_block;
        *directions[axis] = direction[frame.axes[axis]] * frame.signs[axis];
    }
    return raycast_blocks(world, scene, block_origin, block_direction,
                          max_host_distance / frame.host_units_per_block);
}

bool ChordLatch::update(std::uint32_t held_mask) {
    if (required_mask_ == 0) return false;
    const bool held = (held_mask & required_mask_) == required_mask_;
    if (!held) {
        armed_ = true;
        return false;
    }
    if (!armed_) return false;
    armed_ = false;
    return true;
}

bool Session::configure(Config config, const HostDescriptor& host) {
    if (!config.enabled || !supports_block_building(host)) {
        disable();
        return false;
    }
    if (!store_) store_.emplace();
    return true;
}

void Session::disable() { store_.reset(); }

FixedTicker::FixedTicker(double step_seconds, std::uint32_t max_steps)
    : step_seconds_(std::isfinite(step_seconds) && step_seconds > 0 ? step_seconds : 0.05),
      max_steps_(max_steps > 0 ? max_steps : 3) {}

TickResult FixedTicker::advance(double elapsed_seconds, bool running) {
    if (!running) {
        reset();
        return {};
    }
    if (!std::isfinite(elapsed_seconds) || elapsed_seconds <= 0) return {};
    accumulator_ += elapsed_seconds;
    const double epsilon = step_seconds_ * 1e-9;
    const auto available = static_cast<std::uint64_t>(std::floor((accumulator_ + epsilon) / step_seconds_));
    const auto steps = static_cast<std::uint32_t>(std::min<std::uint64_t>(available, max_steps_));
    accumulator_ -= static_cast<double>(steps) * step_seconds_;
    double dropped = 0;
    if (available > steps) {
        dropped = static_cast<double>(available - steps) * step_seconds_;
        accumulator_ -= dropped;
    }
    if (accumulator_ < epsilon) accumulator_ = 0;
    return {steps, dropped};
}

void FixedTicker::reset() { accumulator_ = 0; }

} // namespace windcrafter
