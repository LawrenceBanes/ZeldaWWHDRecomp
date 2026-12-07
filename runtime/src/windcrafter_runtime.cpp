#include "windcrafter/adapter.hpp"

#include "windcrafter/core.hpp"
#include "input.h"
#include "guest_addr.h"
#include "mods/story_actors.h"
#include "platform/host.h"
#include "runtime.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace windcrafter::adapter {
namespace {

constexpr char kModId[] = "windcrafter-grass-block";
constexpr char kModelId[] = "grass-block";
constexpr char kBlockId[] = "minecraft:grass_block";
constexpr std::uint32_t kMasterChord = input::kStickL | input::kStickR;
constexpr std::uint32_t kPlaceButton = input::kA;
constexpr std::uint32_t kBreakButton = input::kB;
constexpr double kHostUnitsPerBlock = 100.0;
constexpr double kReach = 450.0;
constexpr std::size_t kMaxLoadedActors = 63;  // the actor loader caps its lifetime history at 128

windcrafter::ChordLatch g_master_latch{kMasterChord};
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_in_gameplay{false};
std::atomic<std::uint8_t> g_pending_actions{0};
std::atomic<bool> g_refresh{true};
std::uint32_t g_last_input_buttons = 0;
bool g_store_loaded = false;
bool g_store_unusable = false;
windcrafter::WorldStore g_store;
windcrafter::SceneIdentity g_last_scene;
bool g_have_scene = false;

constexpr std::uint8_t kPlace = 1u << 0;
constexpr std::uint8_t kBreak = 1u << 1;

std::filesystem::path save_path() {
    return std::filesystem::path(host::config_dir()) / "WindCrafter" / "blocks.bin";
}

bool load_store() {
    if (g_store_loaded) return !g_store_unusable;
    g_store_loaded = true;
    try {
        const auto path = save_path();
        if (!std::filesystem::exists(path)) {
            g_store = {};
            return true;
        }
        auto loaded = windcrafter::WorldStore::load(path);
        if (!loaded) {
            g_store_unusable = true;
            LOG("[windcrafter] crossover save is invalid; preserving it and leaving the feature off");
            return false;
        }
        g_store = std::move(*loaded);
        LOG("[windcrafter] loaded %zu saved blocks", g_store.block_count());
        return true;
    } catch (const std::exception& e) {
        g_store_unusable = true;
        LOG("[windcrafter] could not read crossover save: %s", e.what());
        return false;
    }
}

std::string current_stage() {
    const auto address = GD(0x1046F0B0) + 0x5134;
    const char* bytes = reinterpret_cast<const char*>(mem::ptr(address));
    const auto size = strnlen(bytes, 8);
    if (!size) return {};
    for (std::size_t i = 0; i < size; ++i)
        if (bytes[i] < 0x20 || bytes[i] > 0x7e) return {};
    return std::string(bytes, size);
}

windcrafter::SceneIdentity identity(const std::string& stage, unsigned room) {
    return {"wwhd", "main", stage + ":" + std::to_string(room)};
}

std::string actor_id(const windcrafter::SceneIdentity& scene, const windcrafter::Cell& cell) {
    const std::string source = scene.scene + ":" + std::to_string(cell.x) + ":" +
                               std::to_string(cell.y) + ":" + std::to_string(cell.z);
    std::uint64_t hash = 14695981039346656037ull;
    for (const unsigned char byte : source) hash = (hash ^ byte) * 1099511628211ull;
    std::ostringstream out;
    out << "block-" << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

std::vector<story_notebook::ManifestActor> actors_for(const windcrafter::SceneIdentity& scene) {
    std::vector<story_notebook::ManifestActor> actors;
    const auto placements = g_store.placements(scene);
    if (placements.size() > kMaxLoadedActors) return actors;
    actors.reserve(placements.size());
    for (const auto& placement : placements) {
        if (placement.id != kBlockId) continue;
        story_notebook::ManifestActor actor;
        actor.id = actor_id(scene, placement.cell);
        actor.actor = "mod";
        actor.kind = "mod";
        actor.model = kModelId;
        actor.behaviour = "static";
        actor.stage = scene.scene.substr(0, scene.scene.find(':'));
        actor.room = unsigned(std::stoul(scene.scene.substr(scene.scene.find(':') + 1)));
        actor.position = {float(double(placement.cell.x) * kHostUnitsPerBlock),
                          float(double(placement.cell.y) * kHostUnitsPerBlock),
                          float(double(placement.cell.z) * kHostUnitsPerBlock)};
        actor.collision_mesh = kModelId;
        actors.push_back(std::move(actor));
    }
    return actors;
}

bool apply_scene(Cpu* cpu, const windcrafter::SceneIdentity& scene, const windcrafter::WorldStore& proposed,
                 std::string& why) {
    const auto previous_placements = g_store.placements(scene);
    const auto proposed_placements = proposed.placements(scene);
    if (proposed_placements.size() > kMaxLoadedActors)
        return why = "this room exceeds the 63 block actor limit", false;
    std::map<windcrafter::Cell, std::string> previous_by_cell, proposed_by_cell;
    for (const auto& placement : previous_placements) previous_by_cell.emplace(placement.cell, placement.id);
    for (const auto& placement : proposed_placements) proposed_by_cell.emplace(placement.cell, placement.id);
    std::vector<std::string> changed;
    for (const auto& [cell, block] : previous_by_cell) {
        const auto found = proposed_by_cell.find(cell);
        if (found == proposed_by_cell.end() || found->second != block) changed.push_back(actor_id(scene, cell));
    }
    for (const auto& [cell, block] : proposed_by_cell) {
        const auto found = previous_by_cell.find(cell);
        if (found == previous_by_cell.end() || found->second != block) changed.push_back(actor_id(scene, cell));
    }
    const auto previous = g_store;
    g_store = proposed;
    auto actors = actors_for(scene);
    g_store = previous;
    std::vector<std::string> pending;
    if (!story_actors::editor_update(kModId, actors, changed, why, &pending, cpu)) return false;
    if (!pending.empty()) {
        why = pending.front();
        return false;
    }
    return true;
}

bool persist(const windcrafter::WorldStore& store) {
    try {
        const auto path = save_path();
        std::filesystem::create_directories(path.parent_path());
        return store.save_atomic(path);
    } catch (const std::exception& e) {
        LOG("[windcrafter] could not save crossover blocks: %s", e.what());
        return false;
    }
}

windcrafter::CoordinateFrame coordinate_frame() {
    windcrafter::CoordinateFrame frame;
    frame.host_units_per_block = kHostUnitsPerBlock;
    return frame;
}

bool camera_ray(Cpu* cpu, windcrafter::Vec3& origin, windcrafter::Vec3& direction) {
    if (!cpu) return false;
    const auto play = GD(0x1046F0B0);
    const auto camera = ld32(play + GI(0x5AF8));
    if (camera < mem::kMem2Start || camera > mem::kMem2End - 0xF4) return false;
    origin = {ldf32(camera + 0xDC), ldf32(camera + 0xE0), ldf32(camera + 0xE4)};
    const windcrafter::Vec3 target{ldf32(camera + 0xE8), ldf32(camera + 0xEC), ldf32(camera + 0xF0)};
    direction = {target.x - origin.x, target.y - origin.y, target.z - origin.z};
    const double length = std::hypot(direction.x, std::hypot(direction.y, direction.z));
    return std::isfinite(origin.x) && std::isfinite(origin.y) && std::isfinite(origin.z) &&
           std::isfinite(length) && length > 1.0;
}

void interact(Cpu* cpu, std::uint32_t link, const windcrafter::SceneIdentity& scene,
              const windcrafter::Vec3& feet, std::int16_t heading, std::uint8_t actions) {
    const double radians = double(heading) * (2.0 * 3.14159265358979323846 / 65536.0);
    const windcrafter::Vec3 heading_direction{std::sin(radians), 0.0, std::cos(radians)};
    const auto frame = coordinate_frame();
    const auto feet_cell = windcrafter::world_to_cell(frame, feet);
    if (!feet_cell) return;
    const windcrafter::Vec3 break_origin{feet.x, feet.y + 50.0, feet.z};
    windcrafter::Vec3 camera_origin{}, direction = heading_direction;
    const bool using_camera = camera_ray(cpu, camera_origin, direction);
    // Use the actual camera orientation but start at Link's upper body. In third person the
    // camera eye can sit more than two blocks behind Link, which would consume the short reach
    // before the ray can reach a block that is already within range of the player.
    const auto ray_origin = break_origin;
    const auto hit = windcrafter::raycast_world_blocks(g_store, scene, frame, ray_origin, direction, kReach);
    LOG("[windcrafter] ray %s source=%s feet=(%.1f,%.1f,%.1f) heading=%d origin=(%.1f,%.1f,%.1f) dir=(%.3f,%.3f,%.3f) reach=%.0f",
        scene.scene.c_str(), using_camera ? "camera" : "heading", feet.x, feet.y, feet.z, int(heading),
        ray_origin.x, ray_origin.y, ray_origin.z, direction.x, direction.y, direction.z, kReach);
    if (hit)
        LOG("[windcrafter] ray hit cell=(%d,%d,%d) face=(%d,%d,%d) distance=%.1f",
            hit->cell.x, hit->cell.y, hit->cell.z, hit->normal.x, hit->normal.y, hit->normal.z, hit->distance);
    else
        LOG("[windcrafter] ray missed existing blocks");
    auto candidate = g_store;

    if (actions & kBreak) {
        std::optional<windcrafter::Cell> target;
        if (hit) {
            target = hit->cell;
        } else {
            // Link's guest heading and the host actor frame do not always share the same forward
            // convention. If the directional ray misses, allow B to break the nearest block
            // whose bounds are within the same interaction reach.
            const double origin_x = break_origin.x / kHostUnitsPerBlock;
            const double origin_y = break_origin.y / kHostUnitsPerBlock;
            const double origin_z = break_origin.z / kHostUnitsPerBlock;
            double nearest = kReach / kHostUnitsPerBlock;
            for (const auto& placement : g_store.placements(scene)) {
                const double x = std::max(std::abs(origin_x - (double(placement.cell.x) + 0.5)) - 0.5, 0.0);
                const double y = std::max(std::abs(origin_y - (double(placement.cell.y) + 0.5)) - 0.5, 0.0);
                const double z = std::max(std::abs(origin_z - (double(placement.cell.z) + 0.5)) - 0.5, 0.0);
                const double distance = std::hypot(x, std::hypot(y, z));
                if (distance < nearest) {
                    nearest = distance;
                    target = placement.cell;
                }
            }
            if (target)
                LOG("[windcrafter] break aim fallback cell=(%d,%d,%d) distance=%.2f blocks",
                    target->x, target->y, target->z, nearest);
        }
        if (!target) {
            LOG("[windcrafter] no block in reach to break");
            return;
        }
        if (!candidate.remove(scene, *target)) {
            LOG("[windcrafter] break target is no longer present");
            return;
        }
    } else if (actions & kPlace) {
        windcrafter::Cell target;
        if (hit) {
            target = {hit->cell.x + hit->normal.x, hit->cell.y + hit->normal.y,
                      hit->cell.z + hit->normal.z};
        } else {
            // Keep a newly placed block far enough from authored island start points for the
            // game's actor placement validator while remaining inside interaction reach.
            const auto step = 4;
            double horizontal_x = using_camera ? direction.x : heading_direction.x;
            double horizontal_z = using_camera ? direction.z : heading_direction.z;
            const double horizontal_length = std::hypot(horizontal_x, horizontal_z);
            if (horizontal_length < 0.05) {
                horizontal_x = heading_direction.x;
                horizontal_z = heading_direction.z;
            } else {
                horizontal_x /= horizontal_length;
                horizontal_z /= horizontal_length;
            }
            target = {feet_cell->x + int(std::lround(horizontal_x * step)), feet_cell->y,
                      feet_cell->z + int(std::lround(horizontal_z * step))};
            if (target.x == feet_cell->x && target.z == feet_cell->z)
                target.z += horizontal_z >= 0 ? step : -step;
        }
        if (!candidate.place(scene, target, kBlockId)) {
            LOG("[windcrafter] placement target is occupied or invalid");
            return;
        }
        LOG("[windcrafter] placing cell=(%d,%d,%d)", target.x, target.y, target.z);
    } else {
        return;
    }

    std::string why;
    if (!apply_scene(cpu, scene, candidate, why)) {
        LOG("[windcrafter] block interaction refused: %s", why.c_str());
        return;
    }
    if (!persist(candidate)) {
        std::string rollback;
        apply_scene(cpu, scene, g_store, rollback);
        LOG("[windcrafter] block change rolled back because its save could not be written");
        return;
    }
    g_store = std::move(candidate);
    LOG("[windcrafter] blocks in %s: %zu", scene.scene.c_str(), g_store.placements(scene).size());
    (void)link;
}

}  // namespace

void filter_pad(input::PadState& pad) {
    const std::uint32_t held = pad.buttons;
    const bool in_gameplay = g_in_gameplay.load(std::memory_order_relaxed);
    const std::uint32_t pressed = held & ~g_last_input_buttons;
    g_last_input_buttons = held;
    if (!in_gameplay) return;

    if (g_master_latch.update(held)) {
        const bool enabled = !g_enabled.load(std::memory_order_relaxed);
        g_enabled.store(enabled, std::memory_order_relaxed);
        g_pending_actions.store(0, std::memory_order_relaxed);
        g_refresh.store(true, std::memory_order_relaxed);
        LOG("[windcrafter] creative block mode %s", enabled ? "on" : "off");
    }
    if ((held & kMasterChord) == kMasterChord) pad.buttons &= ~kMasterChord;

    const bool enabled = g_enabled.load(std::memory_order_relaxed);
    if (!enabled) return;
    std::uint8_t action = 0;
    if (pressed & kPlaceButton) action |= kPlace;
    if (pressed & kBreakButton) action |= kBreak;
    if (action) g_pending_actions.fetch_or(action, std::memory_order_relaxed);
    pad.buttons &= ~(kPlaceButton | kBreakButton);
}

void link_tick(Cpu* cpu, std::uint32_t link) {
    if (!cpu || !link || link < mem::kMem2Start || link >= mem::kMem2End) return;
    const bool enabled = g_enabled.load(std::memory_order_relaxed);
    if (enabled && !load_store()) {
        g_enabled.store(false, std::memory_order_relaxed);
        g_refresh.store(true, std::memory_order_relaxed);
        return;
    }

    const auto stage = current_stage();
    if (stage.empty() || stage == "sea_T" || stage == "Name") {
        g_in_gameplay.store(false, std::memory_order_relaxed);
        g_pending_actions.store(0, std::memory_order_relaxed);
        g_have_scene = false;
        return;
    }
    g_in_gameplay.store(true, std::memory_order_relaxed);
    const auto room = ld8(link + 0x0e);
    if (room > 63) return;
    const auto scene = identity(stage, room);
    const bool changed_scene = !g_have_scene || !(scene == g_last_scene);
    if (changed_scene || g_refresh.exchange(false, std::memory_order_relaxed)) {
        const auto proposed = enabled ? g_store : windcrafter::WorldStore{};
        std::string why;
        if (!apply_scene(cpu, scene, proposed, why))
            LOG("[windcrafter] scene actor update refused: %s", why.c_str());
        g_last_scene = scene;
        g_have_scene = true;
    }

    const std::uint8_t actions = g_pending_actions.exchange(0, std::memory_order_relaxed);
    if (!enabled || !actions) return;
    const windcrafter::Vec3 feet{ldf32(link + 0x314), ldf32(link + 0x318), ldf32(link + 0x31c)};
    if (!std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z)) return;
    const auto heading = static_cast<std::int16_t>(ld16(link + 0x322));
    interact(cpu, link, scene, feet, heading, actions);
}

}  // namespace windcrafter::adapter
