#ifdef NDEBUG
#undef NDEBUG
#endif

#include "windcrafter/core.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>

using namespace windcrafter;

namespace {

void append_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8)
        out.push_back(static_cast<std::uint8_t>(value >> shift));
}

void append_string(std::vector<std::uint8_t>& out, const std::string& value) {
    append_u16(out, static_cast<std::uint16_t>(value.size()));
    out.insert(out.end(), value.begin(), value.end());
}

std::uint32_t test_crc32(const std::uint8_t* bytes, std::size_t count) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < count; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

std::vector<std::uint8_t> version_one_save() {
    std::vector<std::uint8_t> out{'W', 'C', 'H', 'D', 'S', 'A', 'V', 'E'};
    append_u16(out, 1);
    append_u32(out, 1);
    append_string(out, "windcrafter.windwaker");
    append_string(out, "slot-1");
    append_string(out, "stage:sea:room:0");
    append_u32(out, 1);
    append_u32(out, static_cast<std::uint32_t>(-17));
    append_u32(out, 3);
    append_u32(out, 42);
    append_u32(out, 42);
    append_u32(out, test_crc32(out.data(), out.size()));
    return out;
}

} // namespace

int main() {
    // Defaults stay vanilla; adapters must explicitly advertise the block-building contract.
    const Config defaults{};
    assert(!defaults.enabled);
    HostDescriptor host{};
    host.capabilities = kBlockBuildingCapabilities;
    assert(supports_block_building(host));
    host.abi_version++;
    assert(!supports_block_building(host));
    host.abi_version = kCoreAbiVersion;
    host.capabilities &= ~capability_bit(Capability::HostCollision);
    assert(!supports_block_building(host));
    host.capabilities = kBlockBuildingCapabilities;
    Session session;
    assert(!session.active() && session.world() == nullptr);
    assert(!session.configure(defaults, host));
    assert(!session.active());
    assert(session.configure(Config{true}, host));
    assert(session.active() && session.world() != nullptr);
    session.disable();
    assert(!session.active());
    host.capabilities = 0;
    assert(!session.configure(Config{true}, host) && !session.active());

    // Orientation, scale, origin and negative coordinates use floor semantics.
    CoordinateFrame frame;
    frame.host_origin = {10, 20, 30};
    frame.axes = {2, 1, 0};
    frame.signs = {-1, 1, 1};
    frame.host_units_per_block = 10;
    frame.block_origin = {100, -2, 7};
    assert(valid(frame));
    auto cell = world_to_cell(frame, {20, 9.9, 40});
    assert((cell && *cell == Cell{99, -4, 8}));
    assert(!world_to_cell(frame, {std::numeric_limits<double>::infinity(), 0, 0}));
    frame.axes[2] = frame.axes[1];
    assert(!valid(frame));

    const SceneIdentity outset{"windcrafter.windwaker", "slot-1", "stage:sea:room:0"};
    const SceneIdentity dungeon{"windcrafter.windwaker", "slot-1", "stage:earth:room:0"};
    WorldStore store;
    const Cell placed{-17, 3, 42};
    assert(store.place(outset, placed, "minecraft:grass_block"));
    assert(store.place(dungeon, placed, "minecraft:dirt"));
    assert(store.get(outset, placed) == "minecraft:grass_block");
    assert(store.get(dungeon, placed) == "minecraft:dirt");
    assert(!store.place(outset, {0, 0, 0}, ""));
    assert(!store.place(outset, {0, 0, 0}, std::string("\xc0\xaf", 2)));
    const auto dirty = store.take_dirty_regions();
    assert(dirty.size() == 2);
    assert((dirty[0].chunk == Chunk{-2, 0, 2}));
    assert(store.take_dirty_regions().empty());

    auto encoded = store.encode();
    auto decoded = WorldStore::decode(encoded);
    assert(decoded && decoded->scene_count() == 2 && decoded->block_count() == 2);
    assert(decoded->get(outset, placed) == "minecraft:grass_block" && decoded->get(dungeon, placed) == "minecraft:dirt");
    assert(decoded->remove(outset, placed));
    assert(!decoded->get(outset, placed) && decoded->get(dungeon, placed) == "minecraft:dirt");
    assert(decoded->take_dirty_regions().size() == 1);
    auto migrated = WorldStore::decode(version_one_save());
    assert(migrated && migrated->get(outset, placed) == "windcrafter:legacy/42");
    const auto migrated_bytes = migrated->encode();
    assert(migrated_bytes.size() > 10 && migrated_bytes[8] == 2 && migrated_bytes[9] == 0);

    // The interim asset provider describes a Minecraft grass block without packaging its textures.
    const BlockTextures grass{
        "minecraft:grass_block",
        "assets/minecraft/textures/block/grass_block_top.png",
        "assets/minecraft/textures/block/grass_block_side.png",
        "assets/minecraft/textures/block/dirt.png",
        "assets/minecraft/textures/block/grass_block_side_overlay.png",
        0x7daa52ff,
        0x7daa52ff,
        true,
    };
    WorldStore mesh_world;
    assert(mesh_world.place(outset, {15, 2, 0}, "minecraft:grass_block"));
    assert(mesh_world.place(outset, {16, 2, 0}, "minecraft:grass_block"));
    const auto left_mesh = build_chunk_mesh(mesh_world, outset, {0, 0, 0}, {grass});
    const auto right_mesh = build_chunk_mesh(mesh_world, outset, {1, 0, 0}, {grass});
    assert(left_mesh.indices.size() == 48 && right_mesh.indices.size() == 48); // seam hides both shared faces.
    assert(left_mesh.vertices.size() == 32 && right_mesh.vertices.size() == 32);
    assert(!left_mesh.batches.empty() && left_mesh.batches.front().texture == grass.side);
    assert(left_mesh.vertices[0].position[0] >= 0 && left_mesh.vertices[0].position[0] <= 16);
    bool has_translucent_overlay = false, saw_translucent = false, top_was_tinted = false;
    for (const MeshBatch& batch : left_mesh.batches) {
        if (batch.translucent) {
            saw_translucent = true;
            has_translucent_overlay |= batch.texture == grass.side_overlay && batch.tint_rgba == grass.overlay_tint_rgba;
        } else {
            assert(!saw_translucent); // alpha overlay batches follow every opaque surface.
        }
    }
    for (std::size_t first = 0; first < left_mesh.vertices.size(); first += 4) {
        const auto& a = left_mesh.vertices[first];
        const auto& b = left_mesh.vertices[first + 1];
        const auto& c = left_mesh.vertices[first + 2];
        const double ux = b.position[0] - a.position[0], uy = b.position[1] - a.position[1],
                     uz = b.position[2] - a.position[2];
        const double vx = c.position[0] - a.position[0], vy = c.position[1] - a.position[1],
                     vz = c.position[2] - a.position[2];
        const double dot = (uy * vz - uz * vy) * a.normal[0] + (uz * vx - ux * vz) * a.normal[1] +
                           (ux * vy - uy * vx) * a.normal[2];
        assert(dot > 0);
    }
    for (const MeshVertex& vertex : left_mesh.vertices) {
        assert(vertex.uv[0] >= 0 && vertex.uv[0] <= 1 && vertex.uv[1] >= 0 && vertex.uv[1] <= 1);
        if (vertex.normal[1] == 1 && vertex.tint_rgba[0] == 0x7d && vertex.tint_rgba[1] == 0xaa)
            top_was_tinted = true;
    }
    assert(has_translucent_overlay && top_was_tinted);

    // DDA selects the first solid cell, reports its outward face and honors range/negative coordinates.
    auto hit = raycast_blocks(mesh_world, outset, {14.5, 2.5, 0.5}, {5, 0, 0}, 2.0);
    assert(hit && (hit->cell == Cell{15, 2, 0}) && (hit->normal == Cell{-1, 0, 0}));
    assert(std::abs(hit->distance - 0.5) < 1e-12);
    assert(!raycast_blocks(mesh_world, outset, {14.5, 2.5, 0.5}, {1, 0, 0}, 0.49));
    hit = raycast_blocks(mesh_world, outset, {17.5, 2.5, 0.5}, {-1, 0, 0}, 2.0);
    assert(hit && (hit->cell == Cell{16, 2, 0}) && (hit->normal == Cell{1, 0, 0}));
    assert(!raycast_blocks(mesh_world, dungeon, {14.5, 2.5, 0.5}, {1, 0, 0}, 2.0));
    assert(!raycast_blocks(mesh_world, outset, {0, 0, 0}, {0, 0, 0}, 2.0));
    hit = raycast_blocks(mesh_world, outset, {15.5, 1.5, 0.5}, {1, 1, 0}, 1.0);
    assert(hit && (hit->cell == Cell{16, 2, 0}) && (hit->normal == Cell{-1, 0, 0}));
    assert(mesh_world.place(outset, {-17, 3, 42}, "minecraft:grass_block"));
    hit = raycast_blocks(mesh_world, outset, {-18.5, 3.5, 42.5}, {1, 0, 0}, 2.0);
    assert(hit && (hit->cell == Cell{-17, 3, 42}) && (hit->normal == Cell{-1, 0, 0}));

    // The host adapter supplies game-space coordinates (here 100 game units per block).
    // Convert the ray origin and reach to grid space so a Link-height ray hits a block at feet level.
    CoordinateFrame game_frame;
    game_frame.host_units_per_block = 100;
    WorldStore game_world;
    assert(game_world.place(outset, {0, 0, -4}, "minecraft:grass_block"));
    hit = raycast_world_blocks(game_world, outset, game_frame, {0, 50, 0}, {0, 0, -1}, 450);
    assert(hit && (hit->cell == Cell{0, 0, -4}) && std::abs(hit->distance - 3.0) < 1e-12);
    assert(!raycast_world_blocks(game_world, outset, game_frame, {0, 50, 0}, {0, 0, -1}, 299));

    // Controller toggle is edge-triggered and rearms only after the full chord is released.
    ChordLatch inventory_chord(0b11);
    assert(!inventory_chord.update(0b01));
    assert(inventory_chord.update(0b11));
    assert(!inventory_chord.update(0b11));
    assert(!inventory_chord.update(0b10));
    assert(!inventory_chord.update(0b10));
    assert(inventory_chord.update(0b11));

    auto corrupted = encoded;
    corrupted[corrupted.size() / 2] ^= 0x40;
    assert(!WorldStore::decode(corrupted));
    assert(!WorldStore::decode(std::vector<std::uint8_t>(encoded.begin(), encoded.end() - 1)));
    auto oversized = encoded;
    oversized.resize(kMaxSaveBytes + 1);
    assert(!WorldStore::decode(oversized));

    const auto temp_save = std::filesystem::temp_directory_path() /
        ("windcrafter-core-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".save");
    assert(store.save_atomic(temp_save));
    assert(store.save_atomic(temp_save)); // replacement leaves a complete previous-or-current file.
    auto from_disk = WorldStore::load(temp_save);
    assert(from_disk && from_disk->block_count() == store.block_count());
    std::filesystem::remove(temp_save);

    FixedTicker ticker(0.05, 3);
    auto ticks = ticker.advance(1.0, true);
    assert(ticks.steps == 3 && std::abs(ticks.dropped_seconds - 0.85) < 1e-9);
    ticks = ticker.advance(0.025, true);
    assert(ticks.steps == 0);
    ticks = ticker.advance(0.025, true);
    assert(ticks.steps == 1);
    ticks = ticker.advance(2.0, false);
    assert(ticks.steps == 0);
    ticks = ticker.advance(0.05, true);
    assert(ticks.steps == 1); // resume starts with current time, not a catch-up burst.

    std::cout << "WindCrafter core v2 checks passed\n";
    return 0;
}
