#include "windcrafter/adapter.hpp"

#include "windcrafter/core.hpp"
#include "input.h"
#include "guest_addr.h"
#include "mods/story_actors.h"
#include "platform/host.h"
#include "runtime.h"
#ifdef WWHD_HORIZON_BRIDGE
#include "horizon_windcrafter_bridge.h"
#include "mods/mod_json.h"
#include <cstdlib>
#endif

#include <atomic>
#include <algorithm>
#include <cmath>
#include <chrono>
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
constexpr std::uint8_t kPlace = 1u << 0;
constexpr std::uint8_t kBreak = 1u << 1;

windcrafter::ChordLatch g_master_latch{kMasterChord};
std::atomic<bool> g_enabled{false};
std::atomic<bool> g_in_gameplay{false};
std::atomic<std::uint8_t> g_pending_actions{0};
std::atomic<int> g_pending_hotbar_delta{0};
std::atomic<bool> g_refresh{true};
std::uint32_t g_last_input_buttons = 0;
bool g_store_loaded = false;
bool g_store_unusable = false;
windcrafter::WorldStore g_store;
windcrafter::SceneIdentity g_last_scene;
bool g_have_scene = false;

bool camera_ray(Cpu* cpu, windcrafter::Vec3& origin, windcrafter::Vec3& direction);
bool apply_scene(Cpu* cpu, const windcrafter::SceneIdentity& scene,
                 const windcrafter::WorldStore& proposed, std::string& why);

#ifdef WWHD_HORIZON_BRIDGE
bool g_horizon_start_attempted = false;
bool g_horizon_failed = false;
bool g_horizon_mapping_ready = false;
bool g_horizon_starter_attempted = false;
windcrafter::Vec3 g_horizon_host_origin{};
windcrafter::Vec3 g_horizon_world_origin{};
std::uint64_t g_horizon_pose_sequence = 0;
int g_horizon_hotbar_slot = 1;
std::chrono::steady_clock::time_point g_horizon_last_pose{};

windcrafter::Vec3 actor_position(const windcrafter::Cell& cell) {
    if (!g_horizon_mapping_ready)
        return {double(cell.x) * kHostUnitsPerBlock, double(cell.y) * kHostUnitsPerBlock,
                double(cell.z) * kHostUnitsPerBlock};
    return {g_horizon_host_origin.x + (double(cell.x) - g_horizon_world_origin.x) * kHostUnitsPerBlock,
            g_horizon_host_origin.y + (double(cell.y) - g_horizon_world_origin.y) * kHostUnitsPerBlock,
            g_horizon_host_origin.z + (double(cell.z) - g_horizon_world_origin.z) * kHostUnitsPerBlock};
}

std::string horizon_reply(const char* raw) {
    if (!raw) return {};
    std::string result(raw);
    wwhd_horizon_free(const_cast<char*>(raw));
    return result;
}

std::string horizon_command(const std::string& command) {
    return horizon_reply(wwhd_horizon_command(command.c_str()));
}

bool start_horizon() {
    if (wwhd_horizon_ready()) return true;
    if (g_horizon_failed) return false;
    if (g_horizon_start_attempted) {
        const auto state = horizon_reply(wwhd_horizon_status());
        if (state.rfind("Horizon startup failed:", 0) == 0 ||
            state == "Horizon gameplay session panicked") {
            g_horizon_failed = true;
            LOG("[windcrafter] embedded Horizon stopped during startup: %s", state.c_str());
        }
        return false;
    }
    g_horizon_start_attempted = true;
    const char* resources = std::getenv("WWHD_HORIZON_RESOURCES");
    if (!resources || !*resources) {
        g_horizon_failed = true;
        LOG("[windcrafter] Horizon resources are missing; install prepared resources at Documents/WindCrafter/Horizon/resources");
        return false;
    }
    const auto root = std::filesystem::path(host::config_dir()) / "WindCrafter" / "Horizon";
    const auto game_dir = root / "game";
    const auto home = root / "home";
    std::filesystem::create_directories(game_dir);
    std::filesystem::create_directories(home);
    const auto resources_path = std::filesystem::absolute(resources).string();
    const auto game_path = std::filesystem::absolute(game_dir).string();
    const auto home_path = std::filesystem::absolute(home).string();
    const int result = wwhd_horizon_start(resources_path.c_str(), game_path.c_str(), home_path.c_str(), "WindCrafter HD");
    if (result != 0) {
        const auto message = horizon_reply(wwhd_horizon_status());
        g_horizon_failed = true;
        LOG("[windcrafter] Horizon startup failed: %s", message.c_str());
        return false;
    }
    LOG("[windcrafter] requested in-process Horizon startup");
    return wwhd_horizon_ready() != 0;
}

bool json_position(const mods::json::Value& value, windcrafter::Vec3& position) {
    if (value.type != mods::json::Value::Array || value.array.size() != 3) return false;
    for (const auto& coordinate : value.array)
        if (coordinate.type != mods::json::Value::Number || !std::isfinite(coordinate.number)) return false;
    position = {value.array[0].number, value.array[1].number, value.array[2].number};
    return true;
}

bool horizon_status(mods::json::Value& status) {
    try {
        status = mods::json::parse(horizon_command("status"));
        return status.type == mods::json::Value::Object && status.get("player").type == mods::json::Value::Object;
    } catch (const std::exception& error) {
        LOG("[windcrafter] invalid Horizon status reply: %s", error.what());
        return false;
    }
}

bool sync_horizon_pose(Cpu* cpu, const windcrafter::Vec3& feet, std::int16_t heading) {
    if (!start_horizon()) return false;
    windcrafter::Vec3 camera_origin{}, direction{};
    if (!camera_ray(cpu, camera_origin, direction)) {
        const double radians = double(heading) * (2.0 * 3.14159265358979323846 / 65536.0);
        direction = {std::sin(radians), 0.0, std::cos(radians)};
    }
    if (!g_horizon_mapping_ready) {
        mods::json::Value current;
        if (!horizon_status(current) ||
            !json_position(current.get("player").get("position"), g_horizon_world_origin)) return false;
        g_horizon_host_origin = feet;
        g_horizon_mapping_ready = true;
        LOG("[windcrafter] mapped Link to Horizon world origin (%.1f,%.1f,%.1f)",
            g_horizon_world_origin.x, g_horizon_world_origin.y, g_horizon_world_origin.z);
    }
    if (!g_horizon_starter_attempted) {
        g_horizon_starter_attempted = true;
        const char* starter = std::getenv("WWHD_HORIZON_STARTER_ITEM");
        if (starter && *starter) {
            const auto reply = horizon_command("give " + std::string(starter) + " 64");
            LOG("[windcrafter] Horizon starter-item handler (%s): %s", starter, reply.c_str());
        }
    }
    const auto now = std::chrono::steady_clock::now();
    if (g_horizon_last_pose.time_since_epoch().count() &&
        now - g_horizon_last_pose < std::chrono::milliseconds(50)) return true;
    const double yaw = std::atan2(-direction.x, direction.z) * 180.0 / 3.14159265358979323846;
    const double pitch = -std::asin(std::clamp(direction.y, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
    const double x = g_horizon_world_origin.x + (feet.x - g_horizon_host_origin.x) / kHostUnitsPerBlock;
    const double y = g_horizon_world_origin.y + (feet.y - g_horizon_host_origin.y) / kHostUnitsPerBlock;
    const double z = g_horizon_world_origin.z + (feet.z - g_horizon_host_origin.z) / kHostUnitsPerBlock;
    const double direction_length = std::hypot(direction.x, std::hypot(direction.y, direction.z));
    if (!std::isfinite(direction_length) || direction_length < 1.0e-8) return false;
    direction = {direction.x / direction_length, direction.y / direction_length, direction.z / direction_length};
    const double ray_x = g_horizon_world_origin.x + (feet.x - g_horizon_host_origin.x) / kHostUnitsPerBlock;
    const double ray_y = g_horizon_world_origin.y + (feet.y + 50.0 - g_horizon_host_origin.y) / kHostUnitsPerBlock;
    const double ray_z = g_horizon_world_origin.z + (feet.z - g_horizon_host_origin.z) / kHostUnitsPerBlock;
    const auto reply = horizon_reply(wwhd_horizon_pose(++g_horizon_pose_sequence, x, y, z, float(yaw), float(pitch),
        ray_x, ray_y, ray_z, direction.x, direction.y, direction.z));
    g_horizon_last_pose = now;
    try {
        const auto result = mods::json::parse(reply);
        return result.type == mods::json::Value::Object && result.get("error").type == mods::json::Value::Null;
    } catch (...) {
        LOG("[windcrafter] invalid Horizon pose reply: %s", reply.c_str());
        return false;
    }
}

bool horizon_target(const mods::json::Value& status, windcrafter::Cell& cell, std::string& block) {
    const auto& target = status.get("target");
    if (target.type != mods::json::Value::Object) return false;
    windcrafter::Vec3 position{};
    if (!json_position(target.get("pos"), position)) return false;
    cell = {int(position.x), int(position.y), int(position.z)};
    block = target.get("block").string();
    return !block.empty();
}

bool horizon_block_state(const windcrafter::Cell& cell, std::string& block) {
    try {
        const auto reply = mods::json::parse(horizon_command("block " + std::to_string(cell.x) + " " +
            std::to_string(cell.y) + " " + std::to_string(cell.z)));
        block = reply.get("block").string();
        return !block.empty();
    } catch (const std::exception& error) {
        LOG("[windcrafter] invalid authoritative Horizon block reply: %s", error.what());
        return false;
    }
}

bool horizon_block_neighborhood(const windcrafter::Cell& center,
    std::vector<std::pair<windcrafter::Cell, std::string>>& blocks) {
    try {
        const auto reply = mods::json::parse(horizon_command("getblocks " + std::to_string(center.x) + " " +
            std::to_string(center.y) + " " + std::to_string(center.z)));
        const auto& entries = reply.get("blocks");
        if (entries.type != mods::json::Value::Array) return false;
        for (const auto& entry : entries.array) {
            const auto& position = entry.get("pos");
            if (position.type != mods::json::Value::Array || position.array.size() != 3) continue;
            if (position.array[0].type != mods::json::Value::Number ||
                position.array[1].type != mods::json::Value::Number ||
                position.array[2].type != mods::json::Value::Number) continue;
            const windcrafter::Cell cell{int(position.array[0].number), int(position.array[1].number),
                                         int(position.array[2].number)};
            const auto& state = entry.get("block");
            if (state.type == mods::json::Value::String)
                blocks.emplace_back(cell, state.string());
        }
        return !blocks.empty();
    } catch (const std::exception& error) {
        LOG("[windcrafter] invalid Horizon block neighborhood reply: %s", error.what());
        return false;
    }
}

void apply_horizon_actor_update(Cpu* cpu, const windcrafter::SceneIdentity& scene,
                                windcrafter::Cell cell, const std::string& block) {
    auto proposed = g_store;
    const bool changed = block == kBlockId ? proposed.place(scene, cell, block) : proposed.remove(scene, cell);
    if (!changed) return;
    std::string why;
    if (!apply_scene(cpu, scene, proposed, why)) {
        LOG("[windcrafter] Horizon block actor update refused: %s", why.c_str());
        return;
    }
    g_store = std::move(proposed);  // render cache only; Horizon owns the block state and save.
    LOG("[windcrafter] rendered Horizon-owned %s at (%d,%d,%d)", block.c_str(), cell.x, cell.y, cell.z);
}

void horizon_interact(Cpu* cpu, const windcrafter::SceneIdentity& scene,
                      const windcrafter::Vec3& feet, std::int16_t heading, std::uint8_t actions) {
    g_horizon_last_pose = {};
    if (!sync_horizon_pose(cpu, feet, heading)) return;
    mods::json::Value before;
    if (!horizon_status(before)) return;
    windcrafter::Cell old_cell{};
    std::string old_block;
    const bool had_target = horizon_target(before, old_cell, old_block);
    const bool breaking = (actions & kBreak) != 0;
    std::vector<std::pair<windcrafter::Cell, std::string>> before_neighbors;
    if (!breaking && had_target) horizon_block_neighborhood(old_cell, before_neighbors);
    const auto click = horizon_command(breaking ? "mouse left click" : "mouse right click");
    LOG("[windcrafter] Horizon %s reply: %s", breaking ? "break" : "place/use", click.c_str());
    mods::json::Value after;
    if (!horizon_status(after)) return;
    if (breaking && had_target) {
        std::string state;
        if (horizon_block_state(old_cell, state)) apply_horizon_actor_update(cpu, scene, old_cell, state);
    } else if (!breaking) {
        std::vector<std::pair<windcrafter::Cell, std::string>> after_neighbors;
        if (had_target && horizon_block_neighborhood(old_cell, after_neighbors)) {
            for (const auto& [cell, before_block] : before_neighbors) {
                const auto changed = std::find_if(after_neighbors.begin(), after_neighbors.end(),
                    [&](const auto& entry) { return entry.first == cell; });
                if (changed != after_neighbors.end() && before_block != kBlockId && changed->second == kBlockId) {
                    apply_horizon_actor_update(cpu, scene, cell, changed->second);
                LOG("[windcrafter] Horizon placement reconciled at (%d,%d,%d)", cell.x, cell.y, cell.z);
                break;
                }
            }
        }
    }
}
#endif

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
        const auto position =
#ifdef WWHD_HORIZON_BRIDGE
            actor_position(placement.cell);
#else
            windcrafter::Vec3{double(placement.cell.x) * kHostUnitsPerBlock,
                              double(placement.cell.y) * kHostUnitsPerBlock,
                              double(placement.cell.z) * kHostUnitsPerBlock};
#endif
        actor.position = {float(position.x), float(position.y), float(position.z)};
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
#ifdef WWHD_HORIZON_BRIDGE
    horizon_interact(cpu, scene, feet, heading, actions);
    (void)link;
    return;
#endif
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
    int hotbar_delta = 0;
    if (pressed & (input::kUp | input::kRight)) ++hotbar_delta;
    if (pressed & (input::kDown | input::kLeft)) --hotbar_delta;
    if (hotbar_delta) {
        g_pending_hotbar_delta.fetch_add(hotbar_delta, std::memory_order_relaxed);
        pad.buttons &= ~(input::kUp | input::kDown | input::kLeft | input::kRight);
    }
    std::uint8_t action = 0;
    if (pressed & kPlaceButton) action |= kPlace;
    if (pressed & kBreakButton) action |= kBreak;
    if (action) g_pending_actions.fetch_or(action, std::memory_order_relaxed);
    pad.buttons &= ~(kPlaceButton | kBreakButton);
}

bool touch_mode_enabled() { return g_enabled.load(std::memory_order_relaxed); }

void touch_set_mode(bool enabled) {
    g_enabled.store(enabled, std::memory_order_relaxed);
    g_pending_actions.store(0, std::memory_order_relaxed);
    g_refresh.store(true, std::memory_order_relaxed);
    LOG("[windcrafter] creative block mode %s (touch)", enabled ? "on" : "off");
}

void touch_place() {
    if (touch_mode_enabled()) g_pending_actions.fetch_or(kPlace, std::memory_order_relaxed);
}

void touch_break() {
    if (touch_mode_enabled()) g_pending_actions.fetch_or(kBreak, std::memory_order_relaxed);
}

void touch_hotbar(int delta) {
    if (touch_mode_enabled() && delta) g_pending_hotbar_delta.fetch_add(delta, std::memory_order_relaxed);
}

void link_tick(Cpu* cpu, std::uint32_t link) {
    if (!cpu || !link || link < mem::kMem2Start || link >= mem::kMem2End) return;
    const bool enabled = g_enabled.load(std::memory_order_relaxed);
#ifndef WWHD_HORIZON_BRIDGE
    if (enabled && !load_store()) {
        g_enabled.store(false, std::memory_order_relaxed);
        g_refresh.store(true, std::memory_order_relaxed);
        return;
    }
#endif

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
#ifdef WWHD_HORIZON_BRIDGE
    if (enabled) {
        const windcrafter::Vec3 pose{ldf32(link + 0x314), ldf32(link + 0x318), ldf32(link + 0x31c)};
        if (std::isfinite(pose.x) && std::isfinite(pose.y) && std::isfinite(pose.z))
            sync_horizon_pose(cpu, pose, static_cast<std::int16_t>(ld16(link + 0x322)));
    }
    if (enabled && g_pending_actions.load(std::memory_order_relaxed) &&
        (!wwhd_horizon_ready() || !g_horizon_mapping_ready)) return;
#endif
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
#ifdef WWHD_HORIZON_BRIDGE
    if (enabled && g_pending_hotbar_delta.load(std::memory_order_relaxed) &&
        (!wwhd_horizon_ready() || !g_horizon_mapping_ready)) return;
    if (enabled) {
        const int delta = g_pending_hotbar_delta.exchange(0, std::memory_order_relaxed);
        if (delta) {
            g_horizon_hotbar_slot = ((g_horizon_hotbar_slot - 1 + delta) % 9 + 9) % 9 + 1;
            const auto reply = horizon_command("hotbar " + std::to_string(g_horizon_hotbar_slot));
            LOG("[windcrafter] Horizon hotbar %d: %s", g_horizon_hotbar_slot, reply.c_str());
        }
    }
#endif
    if (!enabled || !actions) return;
    const windcrafter::Vec3 feet{ldf32(link + 0x314), ldf32(link + 0x318), ldf32(link + 0x31c)};
    if (!std::isfinite(feet.x) || !std::isfinite(feet.y) || !std::isfinite(feet.z)) return;
    const auto heading = static_cast<std::int16_t>(ld16(link + 0x322));
    interact(cpu, link, scene, feet, heading, actions);
}

}  // namespace windcrafter::adapter
