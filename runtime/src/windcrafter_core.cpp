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
    return !id.empty() && id.size() <= kMaxIdBytes && id.find('\0') == std::string::npos;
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

bool WorldStore::place(const SceneIdentity& scene, Cell cell, std::uint32_t state) {
    if (!valid_scene(scene) || state == 0) return false;
    auto& scene_blocks = blocks_[scene];
    const auto existing = scene_blocks.find(cell);
    if (existing != scene_blocks.end()) {
        if (existing->second != state) {
            existing->second = state;
            dirty_.insert({scene, chunk_for(cell)});
        }
        return true;
    }
    if (block_count_ >= kMaxSavedBlocks) {
        if (scene_blocks.empty()) blocks_.erase(scene);
        return false;
    }
    scene_blocks.emplace(cell, state);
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

std::optional<std::uint32_t> WorldStore::get(const SceneIdentity& scene, Cell cell) const {
    const auto scene_it = blocks_.find(scene);
    if (scene_it == blocks_.end()) return std::nullopt;
    const auto block_it = scene_it->second.find(cell);
    if (block_it == scene_it->second.end()) return std::nullopt;
    return block_it->second;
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
        for (const auto& [cell, state] : blocks) {
            if (state == 0) return {};
            append_u32(out, static_cast<std::uint32_t>(cell.x));
            append_u32(out, static_cast<std::uint32_t>(cell.y));
            append_u32(out, static_cast<std::uint32_t>(cell.z));
            append_u32(out, state);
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
        version != kSaveVersion || !reader.u32(scene_count) || scene_count > kMaxScenes)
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
            std::uint32_t x = 0, y = 0, z = 0, state = 0;
            if (!reader.u32(x) || !reader.u32(y) || !reader.u32(z) || !reader.u32(state) || state == 0)
                return std::nullopt;
            Cell cell{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                      static_cast<std::int32_t>(z)};
            if (!blocks.emplace(cell, state).second) return std::nullopt;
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
