#include "windcrafter/core.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <limits>

using namespace windcrafter;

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
    assert(store.place(outset, placed, 5));
    assert(store.place(dungeon, placed, 9));
    assert(store.get(outset, placed) == 5);
    assert(store.get(dungeon, placed) == 9);
    assert(!store.place(outset, {0, 0, 0}, 0));
    const auto dirty = store.take_dirty_regions();
    assert(dirty.size() == 2);
    assert((dirty[0].chunk == Chunk{-2, 0, 2}));
    assert(store.take_dirty_regions().empty());

    auto encoded = store.encode();
    auto decoded = WorldStore::decode(encoded);
    assert(decoded && decoded->scene_count() == 2 && decoded->block_count() == 2);
    assert(decoded->get(outset, placed) == 5 && decoded->get(dungeon, placed) == 9);
    assert(decoded->remove(outset, placed));
    assert(!decoded->get(outset, placed) && decoded->get(dungeon, placed) == 9);
    assert(decoded->take_dirty_regions().size() == 1);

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

    std::cout << "WindCrafter core v1 checks passed\n";
    return 0;
}
