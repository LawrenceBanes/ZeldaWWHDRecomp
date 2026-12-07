#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace windcrafter {

inline constexpr std::uint32_t kCoreAbiVersion = 1;
inline constexpr std::uint16_t kSaveVersion = 1;
inline constexpr std::size_t kMaxSaveBytes = 64u * 1024u * 1024u;
inline constexpr std::uint32_t kMaxSavedBlocks = 1'000'000;

// Runtime representation of the master setting. A default-constructed configuration stays vanilla.
struct Config {
    bool enabled = false;
};

enum class Capability : std::uint64_t {
    SceneIdentity = 1ull << 0,
    CoordinateFrame = 1ull << 1,
    PlayerPose = 1ull << 2,
    CameraRay = 1ull << 3,
    HostRendering = 1ull << 4,
    HostCollision = 1ull << 5,
    InputRouting = 1ull << 6,
    NativeItems = 1ull << 7,
    Persistence = 1ull << 8,
};

struct HostDescriptor {
    std::uint32_t abi_version = kCoreAbiVersion;
    std::uint32_t struct_size = 16;
    std::uint64_t capabilities = 0;
};

constexpr std::uint64_t capability_bit(Capability value) {
    return static_cast<std::uint64_t>(value);
}

inline constexpr std::uint64_t kBlockBuildingCapabilities =
    capability_bit(Capability::SceneIdentity) | capability_bit(Capability::CoordinateFrame) |
    capability_bit(Capability::PlayerPose) | capability_bit(Capability::CameraRay) |
    capability_bit(Capability::HostRendering) | capability_bit(Capability::HostCollision) |
    capability_bit(Capability::Persistence);

bool supports_block_building(const HostDescriptor& host);

struct Vec3 {
    double x = 0;
    double y = 0;
    double z = 0;
};

struct Cell {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    friend bool operator<(const Cell& a, const Cell& b) {
        return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
    }
    friend bool operator==(const Cell& a, const Cell& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }
};

struct SceneIdentity {
    std::string host;
    std::string save;
    std::string scene;

    friend bool operator<(const SceneIdentity& a, const SceneIdentity& b) {
        return std::tie(a.host, a.save, a.scene) < std::tie(b.host, b.save, b.scene);
    }
    friend bool operator==(const SceneIdentity& a, const SceneIdentity& b) {
        return a.host == b.host && a.save == b.save && a.scene == b.scene;
    }
};

struct Chunk {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    friend bool operator<(const Chunk& a, const Chunk& b) {
        return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z);
    }
    friend bool operator==(const Chunk& a, const Chunk& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    }
};

struct DirtyRegion {
    SceneIdentity scene;
    Chunk chunk;

    friend bool operator<(const DirtyRegion& a, const DirtyRegion& b) {
        return std::tie(a.scene, a.chunk) < std::tie(b.scene, b.chunk);
    }
};

// host_units_per_block is measured by the host adapter. axes maps each block axis to a host
// axis, and signs gives its orientation. block_origin lets a host keep grid coordinates stable
// when a scene uses a moving/floating origin.
struct CoordinateFrame {
    Vec3 host_origin{};
    std::array<std::int8_t, 3> axes{0, 1, 2};
    std::array<std::int8_t, 3> signs{1, 1, 1};
    double host_units_per_block = 1;
    Cell block_origin{};
};

bool valid(const CoordinateFrame& frame);
std::optional<Cell> world_to_cell(const CoordinateFrame& frame, Vec3 host_position);

class WorldStore {
public:
    bool place(const SceneIdentity& scene, Cell cell, std::uint32_t block_state);
    bool remove(const SceneIdentity& scene, Cell cell);
    std::optional<std::uint32_t> get(const SceneIdentity& scene, Cell cell) const;
    std::size_t scene_count() const { return blocks_.size(); }
    std::size_t block_count() const { return block_count_; }
    std::vector<DirtyRegion> take_dirty_regions();

    std::vector<std::uint8_t> encode() const;
    static std::optional<WorldStore> decode(const std::vector<std::uint8_t>& bytes);
    bool save_atomic(const std::filesystem::path& destination) const;
    static std::optional<WorldStore> load(const std::filesystem::path& source);

private:
    std::map<SceneIdentity, std::map<Cell, std::uint32_t>> blocks_;
    std::set<DirtyRegion> dirty_;
    std::size_t block_count_ = 0;
};

// Owns only per-session crossover state. No store exists until an enabled setting and a compatible
// host have both been supplied; disabling drops the in-memory state while leaving serialized data alone.
class Session {
public:
    bool configure(Config config, const HostDescriptor& host);
    void disable();
    bool active() const { return store_.has_value(); }
    WorldStore* world() { return store_ ? &*store_ : nullptr; }

private:
    std::optional<WorldStore> store_;
};

struct TickResult {
    std::uint32_t steps = 0;
    double dropped_seconds = 0;
};

// A bounded fixed-step clock. Pausing clears stale time so backgrounding cannot trigger a burst.
class FixedTicker {
public:
    explicit FixedTicker(double step_seconds = 0.05, std::uint32_t max_steps = 3);
    TickResult advance(double elapsed_seconds, bool running);
    void reset();

private:
    double step_seconds_;
    std::uint32_t max_steps_;
    double accumulator_ = 0;
};

} // namespace windcrafter
