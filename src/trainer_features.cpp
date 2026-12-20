#include "trainer_features.hpp"

#include "fault_guard.hpp"
#include "game_features.hpp"
#include "logger.hpp"
#include "process_memory.hpp"
#include "vehicle_spawn.hpp"
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace trainer_features {
namespace {
using namespace native_invoker;
using i18n::Text;
constexpr std::uint64_t player = 0x2DFE46C8D8A0DAA1, exists = 0xD1F0E9882BD42914;
constexpr std::uint64_t current_vehicle = 0xE5D157829F6B52FE;
constexpr std::uint64_t get_entity_speed = 0x5ACC207E04945AEF;
constexpr std::uint64_t set_entity_invincible = 0x3BD903475A3C78C9;
constexpr std::uint64_t set_entity_can_be_damaged = 0x46F179E0F2F92ADD;
constexpr std::uint64_t set_entity_has_gravity = 0x5EF7C058F31248D7;
constexpr std::uint64_t get_entity_health = 0x158C3F087DC97878;
constexpr std::uint64_t get_entity_max_health = 0x92E8F3C3EA28A89F;
constexpr std::uint64_t set_entity_health = 0x742054EA53D89812;
constexpr std::uint64_t set_vehicle_strong = 0x36077FC254CEAAEA;
constexpr std::uint64_t set_vehicle_tyres_can_burst = 0xCAEF901A142F5B16;
constexpr std::uint64_t set_vehicle_can_be_visibly_damaged = 0x17EEABE3B407ECE5;
constexpr std::uint64_t set_vehicle_fixed = 0x562E51A9867EED7D;
constexpr std::uint64_t get_vehicle_body_health = 0x81CC3E91BDEEC47A;
constexpr std::uint64_t set_entity_visible = 0x37B27ED0E86B4B03;
constexpr std::uint64_t ragdoll = 0xA95AB1D54ED7C88F;
constexpr std::uint64_t set_ped_max_time_underwater = 0xD7261ADD945BD73A;
constexpr std::uint64_t tyres = 0xCAEF901A142F5B16;
constexpr std::uint64_t armour_max = 0x9B2B5774602469A3, armour_set = 0xC3357AF4A6E5DEC9;
constexpr std::uint64_t focus = 0x99BABF1DDA091077, clear_focus = 0x1B6C104179335083;
constexpr std::uint64_t collision_request = 0xAF2E76B07C5728E9, collision_ready = 0xEC63BA54940423B9;
constexpr std::uint64_t ground_query = 0x9CE61954D5D63565;
constexpr std::uint64_t coordinates = 0x6C660BB25792A0F9, heading_get = 0x91D0AAF83DCF226A;
constexpr std::uint64_t move = 0xA3DF0FC3F6E71CA9;
constexpr std::uint64_t freeze = 0x294E68AB82610485, is_frozen = 0xA848BFF0F7C2B682;
constexpr std::uint64_t collision = 0xF6BAC47309907DF6;
constexpr std::uint64_t collision_disabled = 0xF0BA562555D0522C, velocity = 0x91692E90E3664484;
constexpr std::uint64_t only_player_damage = 0xCF6A2BCFB8CA6797;
constexpr std::uint64_t camera_rotation = 0xA7D6A859FDAD2D4A;
constexpr std::uint64_t model_is_ped = 0x292E82253C0F6216;
constexpr std::uint64_t model_get = 0x6DEF2C9A2589560C;
constexpr std::uint64_t model_request = 0x9DB903CF05D701C5;
// The 64-bit model-loaded check vehicle spawning uses (analysis/vehicle-spawn-scarlett.md);
// 0x8D3BF9249A7145EE, the GTA V-named guess, faults when given a Ped model key.
constexpr std::uint64_t model_loaded = 0x622A2E49ED7C4747;
constexpr std::uint64_t model_release = 0xD742B065B5269106;
constexpr std::uint64_t create_ped = 0xC3A8018F37C83A00;
constexpr std::uint64_t delete_entity = 0x18DF83E9A16B15F6;
constexpr std::uint64_t is_entity_a_ped = 0xD225B15A307E896E;
constexpr std::uint64_t mod_add = 0xF8D9720AB9633C40, mod_remove = 0xBAF45734DD937C4E;
constexpr std::uint64_t nitro_fill = 0xF8608BD96BB7A1E7;
constexpr std::uint32_t nitro_category = 0xCF237743, nitro_part = 0x587B20F4;
constexpr std::uint64_t tracker_burst_check = 0x0522993D57192214;
constexpr std::uint64_t tracker_tyre_fix = 0xE96DF8FD94B93678;
constexpr std::uint32_t tracker_category = 0x8C570222;
constexpr std::uint32_t known_trackers[]{0x8BC8BE8D, 0xBCD8A25F, 0x3A402C7E, 0x6CFDDD3E};

constexpr auto count = static_cast<std::size_t>(Toggle::Count);
std::array<std::atomic<bool>, count> desired{};
struct Applied {
    Entity entity{};
    bool active{};
    bool flag{};
    int state{};
    ULONGLONG last_apply{};
};
std::array<Applied, count> applied{};
struct PedSpawnWork {
    Ped player{};
    std::uint64_t model{};
    Vector3 position{};
    float heading{};
    ULONGLONG started{};
    ULONGLONG next_poll{};
    bool active{};
} ped_spawn_work;
std::vector<Ped> spawned_peds;
std::atomic<bool> ped_spawn_pending_state{};
std::atomic<std::size_t> spawned_ped_count_state{};
constexpr std::size_t max_spawned_peds = 8;
std::atomic<float> noclip_speed{10.0f};
std::atomic<HWND> menu_window{};
std::atomic<float> vehicle_speed_mps{std::numeric_limits<float>::quiet_NaN()};
std::atomic<float> vehicle_engine_current{std::numeric_limits<float>::quiet_NaN()};
std::atomic<float> vehicle_engine_maximum{std::numeric_limits<float>::quiet_NaN()};
ULONGLONG vehicle_speed_last_update{};
ULONGLONG vehicle_engine_last_update{};
Entity vehicle_engine_target{};
ULONGLONG last_noclip{};
bool stopping{};
std::atomic<bool> teleport_active{};
std::atomic<bool> tracker_is_pending{};
struct TrackerRemoval {
    Ped ped{};
    Entity vehicle{};
    std::uint32_t entity_id{};
    std::uint32_t part{};
    unsigned attempts{};
    ULONGLONG started{}, last_submit{}, last_check{};
} tracker_removal;
Entity auto_repair_vehicle{};
ULONGLONG auto_repair_last_check{};
ULONGLONG auto_repair_last_repair{};
ULONGLONG vehicle_invincibility_last_apply{};
struct Teleport {
    Ped ped{};
    Entity entity{};
    Vector3 target{};
    Vector3 origin{};
    float heading{};
    float origin_heading{};
    bool ground{};
    bool moved{};
    bool origin_valid{};
    bool undo{};
    ULONGLONG started{}, placed{};
    unsigned ready_samples{};
} teleport;
struct TeleportUndo {
    Ped ped{};
    Entity entity{};
    Vector3 position{};
    float heading{};
    bool available{};
} last_teleport;
std::atomic<bool> has_teleport_undo{};
struct Nitro {
    Entity vehicle{};
    std::uint32_t original{};
    enum class Phase { Idle, Installing, Active, Restoring } phase{};
    ULONGLONG submitted{};
} nitro;

template<class T> bool read(std::uintptr_t address, T& value) noexcept {
    return address && !process_memory::read(address, {reinterpret_cast<char*>(&value), sizeof(value)});
}
bool handlers(std::initializer_list<std::uint64_t> hashes) noexcept {
    return ready() && std::all_of(hashes.begin(), hashes.end(), [](auto hash) { return find_handler(hash) != nullptr; });
}
bool executable(std::uintptr_t rva) noexcept {
    const auto base = game_image_base();
    MEMORY_BASIC_INFORMATION info{};
    return base && VirtualQuery(reinterpret_cast<void*>(base + rva), &info, sizeof(info)) &&
        info.State == MEM_COMMIT && info.AllocationBase == reinterpret_cast<void*>(base) &&
        !(info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}
std::uintptr_t resolve(Entity guid) noexcept;
std::uintptr_t component(Entity guid, std::uintptr_t getter) noexcept;
void restore_one(Toggle feature);
void infinite_breath_tick(Ped ped) {
    constexpr auto index = static_cast<std::size_t>(Toggle::InfiniteBreath);
    auto& state = applied[index];
    if (!desired[index].load()) return;
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) {
        restore_one(Toggle::InfiniteBreath);
        return;
    }
    if (state.active && !(state.entity == ped)) restore_one(Toggle::InfiniteBreath);
    const auto now = GetTickCount64();
    if (state.active && now - state.last_apply < 750) return;
    invoke<void>(set_ped_max_time_underwater, ped, 100000.0f);
    state.entity = ped;
    state.active = true;
    state.last_apply = now;
}
// These accessors and offsets were checked against Scarlett workers, not copied from PS5.
std::uintptr_t resolve(Entity guid) noexcept {
    if (!guid.IsValid() || !executable(0x007BA630)) return 0;
    std::uintptr_t entity{};
    fault_guard::guarded([&] {
        entity = reinterpret_cast<std::uintptr_t (*)(const Entity*)>(game_image_base() + 0x007BA630)(&guid);
    });
    return entity;
}
std::uintptr_t component(Entity guid, std::uintptr_t getter) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t id{};
    if (!read(entity ? entity + 0x9C : 0, id) || !executable(getter)) return 0;
    std::uintptr_t result{};
    fault_guard::guarded([&] {
        result = reinterpret_cast<std::uintptr_t (*)(std::uint32_t)>(game_image_base() + getter)(id);
    });
    return result;
}
bool vehicle_part(Entity guid, std::uint32_t category, std::uint32_t& part) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t id{};
    if (!read(entity ? entity + 0x9C : 0, id) || !component(guid, 0x04E681D0) ||
        !executable(0x01244DC0)) return false;
    return fault_guard::guarded([&] {
        // Scarlett's accessor reads the part at +0x20, unlike the PS5 menu's +0x1C.
        reinterpret_cast<void (*)(std::uint32_t*, std::uint32_t, std::uint32_t)>(
            game_image_base() + 0x01244DC0)(&part, id, category);
    });
}
enum class TrackerScan { Failed, Absent, Found, NotRemovable };
struct TrackerPart { std::uint32_t id{}; bool removable{}; };
TrackerScan scan_tracker(Entity guid, TrackerPart& tracker) noexcept {
    const auto entity = resolve(guid);
    std::uint32_t entity_id{}, count{};
    std::uintptr_t comp{}, entries{};
    if (!read(entity ? entity + 0x9C : 0, entity_id) || !(comp = component(guid, 0x04E681D0)) ||
        !read(comp + 0x304, count) || !read(comp + 0x308, entries) || count > 256 ||
        (count != 0 && !entries) || entries > std::numeric_limits<std::uintptr_t>::max() -
            static_cast<std::uintptr_t>(count) * sizeof(std::uintptr_t)) return TrackerScan::Failed;

    for (std::uint32_t i = 0; i < count; ++i) {
        std::uintptr_t entry{}, definition{};
        std::uint32_t category{}, part{};
        std::uint8_t removable{};
        if (!read(entries + static_cast<std::uintptr_t>(i) * sizeof(entry), entry) || !entry ||
            !read(entry + 0x10, definition)) return TrackerScan::Failed;
        if (!definition) continue;
        if (!read(definition + 0x0C, category)) return TrackerScan::Failed;
        if (category != tracker_category) continue;
        if (!read(entry + 0x20, part) || !read(entry + 0x19, removable)) return TrackerScan::Failed;
        if (std::find(std::begin(known_trackers), std::end(known_trackers), part) == std::end(known_trackers))
            continue;
        tracker = {part, removable == 1};
        return tracker.removable ? TrackerScan::Found : TrackerScan::NotRemovable;
    }
    return TrackerScan::Absent;
}
bool vehicle_entity_id(Entity vehicle, std::uint32_t& id) noexcept {
    const auto entity = resolve(vehicle);
    return entity && read(entity + 0x9C, id);
}

// The live slot-list ABI is described in Kerosene's vehicle mod shop research (MIT),
// credited there to menyoo-dx12, fraustiz, and Gamen0ut.
// game_image_base() validates the Scarlett image timestamp and size before returning it.
constexpr std::uintptr_t shop_slots_rva = 0x03816DB0, shop_parts_rva = 0x03817190;
constexpr std::uintptr_t shop_free_rva = 0x04D9C130;
constexpr std::uint64_t shop_paint_rgb = 0xCC9674C536710C5C;
struct ShopList { std::uint32_t capacity{}, size{}; std::uintptr_t data{}, reserved[2]{}; };
std::mutex shop_mutex;
std::shared_ptr<const VehicleShop> shop_result;
std::atomic<bool> shop_busy{};
bool shop_faulted = false; // Script thread only.
struct PendingShopFit {
    Entity vehicle{};
    std::uint32_t entity_id{}, slot{}, previous{}, requested{};
    std::uint64_t verify_at{};
};
std::optional<PendingShopFit> pending_shop_fit;

Entity shop_vehicle() {
    const auto ped = invoke<Ped>(player, 0);
    const auto vehicle = ped.IsValid() ? invoke<Entity>(current_vehicle, ped, false) : Entity{};
    return vehicle.IsValid() && invoke<bool>(exists, vehicle) ? vehicle : Entity{};
}

bool read_shop_list(std::uint32_t entity, std::uint32_t slot, std::vector<std::uint32_t>& out) {
    if (shop_faulted || !executable(shop_slots_rva) || !executable(shop_parts_rva) || !executable(shop_free_rva))
        return false;
    const auto base = game_image_base();
    ShopList list{};
    const bool called = fault_guard::guarded([&] {
        if (slot) reinterpret_cast<void (*)(std::uint32_t, std::uint32_t, ShopList*)>(
            base + shop_parts_rva)(entity, slot, &list);
        else reinterpret_cast<void (*)(std::uint32_t, ShopList*)>(base + shop_slots_rva)(entity, &list);
    });
    bool valid = called && list.size <= 65536 && (!list.size || list.data);
    if (valid && list.size) {
        out.resize(list.size);
        valid = !process_memory::read(list.data, {reinterpret_cast<char*>(out.data()), out.size() * sizeof(out[0])});
    }
    if (called && list.data) {
        const bool freed = fault_guard::guarded([&] {
            reinterpret_cast<void (*)(std::uintptr_t)>(base + shop_free_rva)(list.data);
        });
        valid = valid && freed;
    }
    if (!valid) {
        out.clear();
        shop_faulted = true;
        gta6master_log::write("Vehicle shop disabled after an invalid or faulted game list.");
    }
    return valid;
}

std::optional<std::uint32_t> paint_color(std::uint32_t part) {
    if (!find_handler(shop_paint_rgb)) return std::nullopt;
    alignas(16) int red{};
    alignas(16) int green{};
    alignas(16) int blue{};
    if (!invoke<bool>(shop_paint_rgb, part, &red, &green, &blue) ||
        red < 0 || red > 255 || green < 0 || green > 255 || blue < 0 || blue > 255) return std::nullopt;
    return (std::uint32_t(red) << 16) | (std::uint32_t(green) << 8) | std::uint32_t(blue);
}

// Catalog layout as described by Kerosene's paint research (MIT), from letilav0/VISE (MIT).
constexpr std::uintptr_t item_catalog_rva = 0x0AB83EB8, item_database_rva = 0x0AB83EC0;
constexpr std::uint64_t mod_item_slot = 0xAC7E989CA0303B7A;
constexpr std::uint32_t third_paint_slot = 0x5A3D8325, paint_trait = 3;
std::shared_ptr<const std::vector<PaintColor>> paint_result; // Guarded by shop_mutex.
// Script thread only. Colors are looked up a few per tick so the game does not hitch.
struct PaintLoad {
    bool started{}, active{};
    std::size_t next{};
    std::vector<std::uint32_t> items;
    std::vector<PaintColor> colors;
} paint_load;

bool is_paint_slot(std::uint32_t slot) noexcept {
    return slot == primary_paint_slot || slot == secondary_paint_slot ||
        slot == secondary_paint_slot_alt || slot == third_paint_slot;
}

bool read_paint_items(std::vector<std::uint32_t>& out) {
    const auto base = game_image_base();
    std::uintptr_t catalog{}, database{}, offsets{};
    std::uint32_t total{};
    if (!base || !read(base + item_catalog_rva, catalog) || !read(base + item_database_rva, database) ||
        !catalog || !database || !read(catalog + 0x14, total) || !read(catalog + 0x18, offsets) ||
        !offsets || !total || total > 262144) return false;
    const auto pointer_like = [](std::uintptr_t value) { return value >= 0x10000 && !(value >> 47); };
    out.assign(total, 0);
    auto* items = out.data();
    std::size_t found{};
    const bool completed = fault_guard::guarded([&] {
        for (std::uint32_t i = 0; i < total; ++i) {
            const auto offset = reinterpret_cast<const std::uint32_t*>(offsets)[i];
            if (!offset) continue;
            const auto entry = database + offset;
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(entry);
            const auto id = *reinterpret_cast<const std::uint32_t*>(entry + 0x20);
            if (bytes[0x19] != 1 || !id) continue;
            const auto meta = *reinterpret_cast<const std::uintptr_t*>(entry + 0x10);
            bool paint = pointer_like(meta) && is_paint_slot(*reinterpret_cast<const std::uint32_t*>(meta + 0x0C));
            const auto traits = *reinterpret_cast<const std::uintptr_t*>(entry + 0x50);
            const auto trait_end = *reinterpret_cast<const std::uint32_t*>(entry + 0x2C);
            const std::uint32_t trait_start = bytes[0x70];
            if (!paint && pointer_like(traits) && trait_end > trait_start && trait_end - trait_start <= 64) {
                const auto* ids = reinterpret_cast<const std::uint32_t*>(traits + bytes[0x71] * 4u);
                for (std::uint32_t j = 0; j < trait_end - trait_start && !paint; ++j) paint = ids[j] == paint_trait;
            }
            if (paint) items[found++] = id;
        }
    });
    out.resize(completed ? found : 0);
    return completed;
}

void publish_paints() {
    gta6master_log::write("Vehicle paint catalog: " + std::to_string(paint_load.items.size()) + " paint items, " +
        std::to_string(paint_load.colors.size()) + " with a color.");
    paint_load.active = false;
    paint_load.items.clear();
    const std::lock_guard lock(shop_mutex);
    paint_result = std::make_shared<std::vector<PaintColor>>(std::move(paint_load.colors));
}

void start_paint_load() {
    if (paint_load.started) return;
    paint_load.started = true;
    if (!handlers({shop_paint_rgb, mod_item_slot}) || !read_paint_items(paint_load.items)) {
        gta6master_log::write("The game's paint catalog could not be read.");
        publish_paints();
        return;
    }
    paint_load.active = true;
}

void paint_load_tick() {
    if (!paint_load.active) return;
    const auto end = std::min(paint_load.next + 100, paint_load.items.size());
    for (; paint_load.next < end; ++paint_load.next) {
        const auto id = paint_load.items[paint_load.next];
        const auto rgb = paint_color(id);
        if (!rgb) continue;
        const auto slot = invoke<std::uint32_t>(mod_item_slot, id);
        if (is_paint_slot(slot)) paint_load.colors.push_back({id, slot, *rgb});
    }
    if (paint_load.next == paint_load.items.size()) publish_paints();
}

VehicleShop read_shop(Entity vehicle) {
    VehicleShop result{};
    result.vehicle = vehicle;
    if (!vehicle.IsValid() || !vehicle_entity_id(vehicle, result.entity_id)) {
        result.status = "Sit in a vehicle, then read it again.";
        result.outcome = ShopOutcome::Warning;
        return result;
    }
    result.model = invoke<std::uint64_t>(model_get, vehicle);
    std::vector<std::uint32_t> slots;
    if (!read_shop_list(result.entity_id, 0, slots)) {
        result.status = "The game could not read this vehicle's mod kit.";
        result.outcome = ShopOutcome::Warning;
        return result;
    }
    for (const auto slot : slots) {
        if (!slot || std::any_of(result.slots.begin(), result.slots.end(),
                [slot](const ShopSlot& entry) { return entry.id == slot; })) continue;
        ShopSlot entry{};
        entry.id = slot;
        std::vector<std::uint32_t> parts;
        entry.readable = read_shop_list(result.entity_id, slot, parts) && vehicle_part(vehicle, slot, entry.fitted);
        if (entry.readable) {
            std::unordered_set<std::uint32_t> included;
            for (const auto part : parts) {
                if (part && included.insert(part).second) entry.parts.push_back({part, paint_color(part)});
            }
        }
        result.slots.push_back(std::move(entry));
    }
    start_paint_load();
    result.status = result.slots.empty() ? "This vehicle has no shop slots." : "Read the current vehicle's mod kit.";
    return result;
}

void publish_shop(VehicleShop result) {
    const std::lock_guard lock(shop_mutex);
    shop_result = std::make_shared<VehicleShop>(std::move(result));
    shop_busy.store(false);
}

void verify_shop_fit() {
    if (!pending_shop_fit || GetTickCount64() < pending_shop_fit->verify_at) return;
    const auto change = *pending_shop_fit;
    pending_shop_fit.reset();
    std::uint32_t id{}, actual{};
    const bool same_entity = invoke<bool>(exists, change.vehicle) &&
        vehicle_entity_id(change.vehicle, id) && id == change.entity_id;
    const bool readable = same_entity && vehicle_part(change.vehicle, change.slot, actual);
    if (readable && !actual && change.previous && change.requested)
        invoke<void>(mod_add, change.vehicle, change.previous, false);
    const auto vehicle = shop_vehicle();
    if (!same_entity || !(vehicle == change.vehicle)) {
        VehicleShop result{};
        result.status = "Vehicle changed. Use Read Current Vehicle before applying parts."; result.outcome = ShopOutcome::Warning;
        publish_shop(std::move(result));
        return;
    }
    auto result = read_shop(vehicle);
    result.outcome = readable && actual == change.requested ? ShopOutcome::Success : ShopOutcome::Warning;
    if (!change.requested)
        result.status = readable && !actual ? "Part removed and verified." :
            readable ? "The slot is not empty. The game kept the part or fitted its own default." :
            "The game did not confirm that the part was removed.";
    else result.status = readable && actual == change.requested ? "Part fitted and verified." :
        "The game did not confirm the new part. The previous part was requested back if the slot was empty.";
    publish_shop(std::move(result));
}
void auto_repair_tick(Entity vehicle) {
    auto& wanted = desired[static_cast<std::size_t>(Toggle::AutoRepair)];
    auto& state = applied[static_cast<std::size_t>(Toggle::AutoRepair)];
    if (!wanted.load() || !vehicle.IsValid() || !invoke<bool>(exists, vehicle)) {
        state = {};
        auto_repair_vehicle = {};
        auto_repair_last_check = 0;
        auto_repair_last_repair = 0;
        return;
    }
    if (!(auto_repair_vehicle == vehicle)) {
        auto_repair_vehicle = vehicle;
        auto_repair_last_check = 0;
        auto_repair_last_repair = 0;
    }
    if (!state.active) {
        state.entity = vehicle;
        state.active = true;
    }
    const auto now = GetTickCount64();
    if (auto_repair_last_check && now - auto_repair_last_check < 3000) return;
    auto_repair_last_check = now;
    std::array<bool, 6> burst{};
    std::uint32_t burst_tyres{};
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre) {
        burst[tyre] = invoke<bool>(tracker_burst_check, vehicle, static_cast<std::int32_t>(tyre), false);
        if (burst[tyre]) ++burst_tyres;
    }
    float engine_current{}, engine_maximum{};
    const bool engine_read = vehicle_spawn::engine_condition(vehicle, engine_current, engine_maximum);
    const bool engine_damaged = engine_read && engine_current < engine_maximum * 0.999f;
    // The reference trainer uses a legacy 900-point threshold. Its own repair callback
    // documents target vehicle health as 0..1, so compare against the target range.
    const float body_current = invoke<float>(get_vehicle_body_health, vehicle);
    const bool body_read = std::isfinite(body_current) && body_current >= 0.0f && body_current <= 1.0f;
    const bool body_damaged = body_read && body_current < 0.999f;
    const bool damage_detected = burst_tyres != 0 || engine_damaged || body_damaged;
    if (!damage_detected && !auto_repair_last_repair) return;
    if (!damage_detected && auto_repair_last_repair &&
        now - auto_repair_last_repair < 10000) return;
    if (!damage_detected) {
        auto_repair_last_repair = 0;
        return;
    }

    invoke<void>(set_vehicle_fixed, vehicle);
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre)
        if (burst[tyre]) invoke<void>(tracker_tyre_fix, vehicle, static_cast<std::int32_t>(tyre));
    auto_repair_last_repair = now;
    std::uint32_t burst_tyres_after{};
    for (std::size_t tyre = 0; tyre < burst.size(); ++tyre)
        if (invoke<bool>(tracker_burst_check, vehicle, static_cast<std::int32_t>(tyre), false))
            ++burst_tyres_after;
    float engine_current_after{}, engine_maximum_after{};
    const bool engine_read_after = vehicle_spawn::engine_condition(
        vehicle, engine_current_after, engine_maximum_after);
    const float body_current_after = invoke<float>(get_vehicle_body_health, vehicle);
    const bool body_read_after = std::isfinite(body_current_after) &&
        body_current_after >= 0.0f && body_current_after <= 1.0f;
    gta6master_log::write("Automatic vehicle repair submitted. burst tyres before repair=" +
        std::to_string(burst_tyres) + ", burst tyres after repair readback=" +
        std::to_string(burst_tyres_after) + ", engine read=" + (engine_read ? "yes" : "no") +
        (engine_read ? ", engine condition=" + std::to_string(engine_current) + "/" +
            std::to_string(engine_maximum) : "") + ", body read=" + (body_read ? "yes" : "no") +
        (body_read ? ", body condition=" + std::to_string(body_current) : "") +
        ", engine after read=" +
        (engine_read_after ? "yes" : "no") + (engine_read_after ? ", engine condition after=" +
            std::to_string(engine_current_after) + "/" + std::to_string(engine_maximum_after) : "") +
        ", body after read=" + (body_read_after ? "yes" : "no") +
        (body_read_after ? ", body condition after=" + std::to_string(body_current_after) : ""));
}
void vehicle_speed_tick(Entity vehicle) {
    const auto window = menu_window.load(std::memory_order_acquire);
    if (!window || !IsWindowVisible(window)) {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_speed_last_update = 0;
        vehicle_engine_last_update = 0;
        vehicle_engine_target = {};
        return;
    }

    const auto now = GetTickCount64();
    if (vehicle_speed_last_update && now - vehicle_speed_last_update < 100) return;
    vehicle_speed_last_update = now;
    if (!vehicle.IsValid()) {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_last_update = 0;
        vehicle_engine_target = {};
        return;
    }

    if (handlers({get_entity_speed})) {
        const auto speed = invoke<float>(get_entity_speed, vehicle);
        vehicle_speed_mps.store(std::isfinite(speed) && speed >= 0.0f ? speed :
            std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    } else {
        vehicle_speed_mps.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    }
    if (!(vehicle == vehicle_engine_target)) {
        vehicle_engine_target = vehicle;
        vehicle_engine_last_update = 0;
        vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
    }
    if (!vehicle_engine_last_update || now - vehicle_engine_last_update >= 500) {
        vehicle_engine_last_update = now;
        float current{}, maximum{};
        if (vehicle_spawn::engine_condition(vehicle, current, maximum) && maximum > 0.0f) {
            vehicle_engine_current.store(current, std::memory_order_release);
            vehicle_engine_maximum.store(maximum, std::memory_order_release);
        } else {
            vehicle_engine_current.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
            vehicle_engine_maximum.store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_release);
        }
    }
}
void finish_tracker_removal(Text result) {
    tracker_removal = {};
    tracker_is_pending.store(false, std::memory_order_release);
    game_features::report_status(result);
}
void tracker_tick(Ped ped, Entity vehicle) {
    if (!tracker_is_pending.load(std::memory_order_acquire)) return;
    const auto now = GetTickCount64();
    if (!(ped == tracker_removal.ped) || !(vehicle == tracker_removal.vehicle) ||
        !invoke<bool>(exists, vehicle)) {
        finish_tracker_removal(Text::TrackerCancelled);
        return;
    }
    std::uint32_t entity_id{};
    if (!vehicle_entity_id(vehicle, entity_id) || entity_id != tracker_removal.entity_id) {
        finish_tracker_removal(Text::TrackerCancelled);
        return;
    }
    if (now - tracker_removal.last_check < 100) return;
    tracker_removal.last_check = now;
    TrackerPart current{};
    const auto scan = scan_tracker(vehicle, current);
    if (scan == TrackerScan::Absent) {
        finish_tracker_removal(Text::TrackerRemoved);
        return;
    }
    if (scan == TrackerScan::NotRemovable) {
        finish_tracker_removal(Text::TrackerNotRemovable);
        return;
    }
    if (scan == TrackerScan::Failed) {
        if (now - tracker_removal.started >= 5000) finish_tracker_removal(Text::TrackerUnconfirmed);
        return;
    }
    if (current.id != tracker_removal.part) {
        finish_tracker_removal(Text::TrackerChanged);
        return;
    }
    if (now - tracker_removal.last_submit < 2000) return;
    if (tracker_removal.attempts >= 3) {
        finish_tracker_removal(Text::TrackerUnconfirmed);
        return;
    }
    tracker_removal.last_submit = now;
    ++tracker_removal.attempts;
    invoke<void>(mod_remove, vehicle, tracker_removal.part);
    gta6master_log::write("Tracker removal retry sent. attempt=" + std::to_string(tracker_removal.attempts));
}
void restore_nitro() {
    if (nitro.phase == Nitro::Phase::Idle || nitro.phase == Nitro::Phase::Restoring) return;
    if (!invoke<bool>(exists, nitro.vehicle) || nitro.original == nitro_part) { nitro = {}; return; }
    invoke<void>(mod_remove, nitro.vehicle, nitro_part);
    if (nitro.original) invoke<void>(mod_add, nitro.vehicle, nitro.original);
    nitro.phase = Nitro::Phase::Restoring;
    nitro.submitted = GetTickCount64();
    gta6master_log::write("Original nitro part restoration requested.");
}
void nitro_tick(Entity vehicle) {
    auto& wanted = desired[static_cast<std::size_t>(Toggle::Nitro)];
    const auto now = GetTickCount64();
    if (!wanted.load() || !(nitro.vehicle == vehicle)) restore_nitro();
    if (nitro.phase == Nitro::Phase::Restoring) {
        std::uint32_t actual{};
        if (!invoke<bool>(exists, nitro.vehicle) ||
            (now - nitro.submitted >= 100 && vehicle_part(nitro.vehicle, nitro_category, actual) && actual == nitro.original)) {
            nitro = {};
        } else if (now - nitro.submitted > 5000) {
            gta6master_log::write("Nitro part restoration could not be confirmed; no retry submitted.");
            game_features::report_status(Text::NitroFailed);
            wanted.store(false);
            nitro = {};
        }
        return;
    }
    if (!wanted.load() || !vehicle.IsValid() || !invoke<bool>(exists, vehicle)) return;
    if (nitro.phase == Nitro::Phase::Idle) {
        std::uint32_t original{};
        if (!vehicle_part(vehicle, nitro_category, original)) return;
        nitro = {vehicle, original, Nitro::Phase::Installing, now};
        if (original != nitro_part) {
            if (original) invoke<void>(mod_remove, vehicle, original);
            invoke<void>(mod_add, vehicle, nitro_part);
        }
        game_features::report_status(Text::NitroPending);
    }
    std::uint32_t actual{};
    if (vehicle_part(vehicle, nitro_category, actual) && actual == nitro_part) {
        if (nitro.phase == Nitro::Phase::Installing) {
            nitro.phase = Nitro::Phase::Active;
            game_features::report_status(Text::NitroApplied);
        }
        // Verified handler 0x04A907B0 -> worker 0x04AA0F10: current = capacity * ratio.
        invoke<void>(nitro_fill, vehicle, 1.0f);
    } else if (nitro.phase == Nitro::Phase::Active || now - nitro.submitted > 5000) {
        wanted.store(false);
        restore_nitro();
        game_features::report_status(Text::NitroFailed);
    }
}
void restore_one(Toggle feature) {
    auto& state = applied[static_cast<std::size_t>(feature)];
    if (!state.active) return;
    if (invoke<bool>(exists, state.entity)) {
        switch (feature) {
        case Toggle::Invisible: invoke<void>(set_entity_visible, state.entity, true); break;
        case Toggle::VehicleInvisible: invoke<void>(set_entity_visible, state.entity, true); break;
        case Toggle::EntityGravity: invoke<void>(set_entity_has_gravity, state.entity, true); break;
        case Toggle::NoRagdoll: invoke<void>(ragdoll, state.entity, true); break;
        case Toggle::BulletproofTyres: invoke<void>(tyres, state.entity, state.flag); break;
        case Toggle::VehicleInvincible:
            invoke<void>(set_entity_invincible, state.entity, false);
            invoke<void>(set_vehicle_strong, state.entity, false);
            invoke<void>(set_vehicle_tyres_can_burst, state.entity, true);
            invoke<void>(set_vehicle_can_be_visibly_damaged, state.entity, true);
            vehicle_invincibility_last_apply = 0;
            break;
        case Toggle::Noclip:
            invoke<void>(velocity, state.entity, Vector3{});
            invoke<void>(collision, state.entity, state.flag, false, false);
            invoke<void>(freeze, state.entity, state.state != 0);
            last_noclip = 0;
            break;
        case Toggle::NoDamage: invoke<void>(set_entity_can_be_damaged, state.entity, true); break;
        case Toggle::FreezePosition: invoke<void>(freeze, state.entity, false); break;
        case Toggle::NoCollision: invoke<void>(collision, state.entity, true, false, false); break;
        case Toggle::OnlyPlayerDamage: invoke<void>(only_player_damage, state.entity, false); break;
        case Toggle::InfiniteBreath: invoke<void>(set_ped_max_time_underwater, state.entity, -1.0f); break;
        default: break;
        }
    }
    state = {};
}
bool capture(Toggle feature, Entity entity, Applied& state) {
    state.entity = entity;
    switch (feature) {
    case Toggle::Invisible:
    case Toggle::VehicleInvisible:
    case Toggle::EntityGravity:
    case Toggle::NoRagdoll:
    case Toggle::NoDamage:
    case Toggle::FreezePosition:
    case Toggle::NoCollision:
    case Toggle::OnlyPlayerDamage:
        break;
    case Toggle::AutoHeal:
        break;
    case Toggle::BulletproofTyres: {
        const auto comp = component(entity, 0x0515D910);
        std::uint32_t flags{};
        if (!read(comp ? comp + 0x10 : 0, flags)) return false;
        state.flag = !(flags & 0x20); // can burst
        break;
    }
    case Toggle::VehicleInvincible: break;
    case Toggle::AutoRepair:
        break;
    case Toggle::Noclip: {
        // _IS_ENTITY_FROZEN reads entity +0x36 bit 1 (worker 0x020842F0).
        // The optional interaction component does not describe this freeze state.
        state.flag = !invoke<bool>(collision_disabled, entity);
        state.state = invoke<bool>(is_frozen, entity) ? 1 : 0;
        break;
    }
    default: return false;
    }
    state.active = true;
    return true;
}
void finish_teleport(Text result) {
    if (result == Text::TeleportVerified) {
        if (teleport.undo) {
            last_teleport = {};
            has_teleport_undo.store(false, std::memory_order_release);
        } else if (teleport.origin_valid) {
            last_teleport = {teleport.ped, teleport.entity, teleport.origin, teleport.origin_heading, true};
            has_teleport_undo.store(true, std::memory_order_release);
        } else {
            last_teleport = {};
            has_teleport_undo.store(false, std::memory_order_release);
        }
    }
    invoke<void>(clear_focus);
    teleport = {};
    teleport_active.store(false);
    game_features::report_status(result);
}
bool finite(Vector3 value) { return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z); }
bool parse_model_key(std::string_view input, std::uint64_t& model) noexcept {
    if (input.starts_with("0x") || input.starts_with("0X")) input.remove_prefix(2);
    if (input.empty() || input.size() > 16) return false;
    const auto [end, error] = std::from_chars(input.data(), input.data() + input.size(), model, 16);
    return error == std::errc{} && end == input.data() + input.size() && model != 0;
}
void release_ped_spawn_model() noexcept {
    if (ped_spawn_work.model && find_handler(model_release))
        invoke<void>(model_release, static_cast<std::uint64_t>(ped_spawn_work.model));
    ped_spawn_work = {};
    ped_spawn_pending_state.store(false, std::memory_order_release);
}
Text begin_ped_spawn(std::uint64_t model, Ped ped) {
    if (ped_spawn_pending_state.load(std::memory_order_acquire) || ped_spawn_work.active)
        return Text::PedSpawnBusy;
    spawned_peds.erase(std::remove_if(spawned_peds.begin(), spawned_peds.end(),
        [](Ped spawned) { return !invoke<bool>(exists, spawned); }), spawned_peds.end());
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    if (spawned_peds.size() >= max_spawned_peds) return Text::PedSpawnLimitReached;
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
    if (!model || !invoke<bool>(model_is_ped, model)) return Text::PedSpawnInvalidModel;
    const auto position = invoke<Vector3>(coordinates, ped, true);
    const auto angle = invoke<float>(heading_get, ped);
    if (!finite(position) || !std::isfinite(angle)) return Text::ActionFailed;
    const float radians = angle * 0.01745329251994329577f;
    ped_spawn_work = {ped, model,
        {position.x - std::sin(radians) * 2.5f,
         position.y + std::cos(radians) * 2.5f, position.z},
        angle, GetTickCount64(), 0, true};
    ped_spawn_pending_state.store(true, std::memory_order_release);
    invoke<void>(model_request, model);
    gta6master_log::write("Requested Ped model key=" + std::to_string(model));
    return Text::PedSpawnLoading;
}
void remove_tracked_peds() noexcept {
    std::vector<Ped> remaining;
    remaining.reserve(spawned_peds.size());
    std::size_t removed{};
    for (const auto ped : spawned_peds) {
        if (!invoke<bool>(exists, ped)) {
            ++removed;
            continue;
        }
        invoke<void>(delete_entity, ped);
        if (invoke<bool>(exists, ped)) remaining.push_back(ped);
        else ++removed;
    }
    spawned_peds = std::move(remaining);
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    gta6master_log::write("Cleanup of tool-spawned Peds. removed=" + std::to_string(removed) +
        ", still present=" + std::to_string(spawned_peds.size()));
}
void ped_spawn_tick() {
    if (!ped_spawn_work.active) return;
    const auto now = GetTickCount64();
    if (!(invoke<Ped>(player, 0) == ped_spawn_work.player) || !invoke<bool>(exists, ped_spawn_work.player)) {
        release_ped_spawn_model();
        game_features::report_status(Text::PedSpawnPlayerChanged);
        return;
    }
    if (now - ped_spawn_work.started > 20000) {
        release_ped_spawn_model();
        game_features::report_status(Text::PedSpawnLoadTimeout);
        return;
    }
    if (now < ped_spawn_work.next_poll) return;
    ped_spawn_work.next_poll = now + 100;
    if (!invoke<bool>(model_loaded, static_cast<std::uint64_t>(ped_spawn_work.model))) return;

    const auto model = ped_spawn_work.model;
    const auto ped = invoke<Ped>(create_ped, static_cast<std::uint64_t>(model),
        ped_spawn_work.position, ped_spawn_work.heading);
    release_ped_spawn_model();
    if (!ped.IsValid() || !invoke<bool>(exists, ped)) {
        game_features::report_status(Text::PedSpawnUnconfirmed);
        gta6master_log::write("CREATE_PED returned no existing entity. model=" + std::to_string(model));
        return;
    }
    if (!invoke<bool>(is_entity_a_ped, ped)) {
        invoke<void>(delete_entity, ped);
        gta6master_log::write("CREATE_PED returned an entity that failed the Ped-type check. model=" +
            std::to_string(model) + ", deleted=" +
            (invoke<bool>(exists, ped) ? "not confirmed" : "yes"));
        game_features::report_status(Text::PedSpawnUnconfirmed);
        return;
    }
    spawned_peds.push_back(ped);
    spawned_ped_count_state.store(spawned_peds.size(), std::memory_order_release);
    gta6master_log::write("Created and tracked Ped. model=" + std::to_string(model) +
        ", guid_low=" + std::to_string(ped.Low) + ", guid_high=" + std::to_string(ped.High));
    game_features::report_status(Text::PedSpawnCreated);
}
void teleport_tick() {
    if (!teleport_active.load()) return;
    const auto ped = invoke<Ped>(player, 0);
    const auto vehicle = ped.IsValid() ? invoke<Entity>(current_vehicle, ped, false) : Entity{};
    const auto target = vehicle.IsValid() ? vehicle : ped;
    if (!(ped == teleport.ped) || !(target == teleport.entity) || !invoke<bool>(exists, target)) {
        finish_teleport(Text::TeleportCancelled); return;
    }
    const auto now = GetTickCount64();
    if (now - teleport.started > 12000) { finish_teleport(Text::TeleportTimedOut); return; }
    if (teleport.moved) {
        if (now - teleport.placed < 100) return;
        const auto after = invoke<Vector3>(coordinates, target, true);
        finish_teleport(finite(after) && std::hypot(after.x - teleport.target.x, after.y - teleport.target.y,
            after.z - teleport.target.z) < 5.0f ? Text::TeleportVerified : Text::TeleportCheckLogs);
        return;
    }
    invoke<void>(collision_request, teleport.target);
    if (teleport.ground) {
        float z{};
        Vector3 normal{};
        auto probe = teleport.target;
        probe.z = std::max(probe.z, 1000.0f);
        if (!invoke<bool>(ground_query, probe, &z, &normal) || !std::isfinite(z)) return;
        teleport.target.z = z + (target == ped ? 0.5f : 1.0f);
    }
    if (!invoke<bool>(collision_ready, teleport.target)) { teleport.ready_samples = 0; return; }
    if (++teleport.ready_samples < 3 || now - teleport.started < 200) return;
    invoke<void>(move, target, teleport.target, teleport.heading, false, std::int32_t{0}, 0.0f);
    teleport.moved = true;
    teleport.placed = now;
}
void noclip_tick(Entity entity) {
    const auto now = GetTickCount64();
    const float elapsed = last_noclip ? std::min((now - last_noclip) / 1000.0f, 0.05f) : 0.0f;
    last_noclip = now;
    invoke<void>(freeze, entity, true);
    invoke<void>(collision, entity, false, false, false);
    invoke<void>(velocity, entity, Vector3{});
    const auto window = GetForegroundWindow();
    DWORD pid{};
    GetWindowThreadProcessId(window, &pid);
    const auto menu = menu_window.load();
    if (pid != GetCurrentProcessId() || (menu && IsWindowVisible(menu)) || teleport_active.load()) return;
    const auto key = [](int value) { return (GetAsyncKeyState(value) & 0x8000) ? 1.0f : 0.0f; };
    float forward = key('W') - key('S'), side = key('D') - key('A'), up = key(VK_SPACE) - key(VK_CONTROL);
    const float length = std::hypot(forward, side, up);
    if (length <= 0) return;
    const auto rotation = invoke<Vector3>(camera_rotation, 2);
    auto position = invoke<Vector3>(coordinates, entity, true);
    if (!finite(rotation) || !finite(position)) return;
    // Scarlett's camera worker 0x03CE1FF0 returns Euler angles in radians.
    const float yaw = rotation.z, pitch = rotation.x;
    const float step = noclip_speed.load() * elapsed * (key(VK_SHIFT) ? 3.0f : 1.0f) / length;
    position.x += (-std::sin(yaw) * std::cos(pitch) * forward + std::cos(yaw) * side) * step;
    position.y += ( std::cos(yaw) * std::cos(pitch) * forward + std::sin(yaw) * side) * step;
    position.z += (std::sin(pitch) * forward + up) * step;
    invoke<void>(move, entity, position, invoke<float>(heading_get, entity), false, 0, 0.0f);
}
} // namespace

std::shared_ptr<const VehicleShop> vehicle_shop_snapshot() {
    const std::lock_guard lock(shop_mutex);
    return shop_result;
}

bool vehicle_shop_busy() noexcept { return shop_busy.load(); }

bool read_vehicle_shop() {
    if (!handlers({player, current_vehicle, exists, model_get}) || shop_busy.exchange(true)) return false;
    if (queue([] { publish_shop(read_shop(shop_vehicle())); })) return true;
    shop_busy.store(false);
    return false;
}

// Catalog paints are not all in the vehicle's own parts list, so they skip that check. The game
// decides whether it takes the paint, and verify_shop_fit reads the slot back.
static bool queue_shop_fit(std::uint32_t slot, std::uint32_t part, bool catalog_paint) {
    const auto snapshot = vehicle_shop_snapshot();
    if (!snapshot || !handlers({player, current_vehicle, exists, mod_add, mod_remove}) ||
        shop_busy.exchange(true)) return false;
    if (queue([snapshot, slot, part, catalog_paint] {
        const auto vehicle = shop_vehicle();
        std::uint32_t id{};
        if (!vehicle.IsValid() || !(vehicle == snapshot->vehicle) || !vehicle_entity_id(vehicle, id) ||
            id != snapshot->entity_id) {
            VehicleShop result{};
            result.status = "Vehicle changed. Use Read Current Vehicle before applying parts."; result.outcome = ShopOutcome::Warning;
            publish_shop(std::move(result));
            return;
        }
        std::vector<std::uint32_t> slots, parts;
        std::uint32_t previous{};
        const bool trainer_owns_nitro = slot == nitro_category &&
            (desired[static_cast<std::size_t>(Toggle::Nitro)].load() || nitro.phase != Nitro::Phase::Idle);
        const auto listed = [&] {
            return read_shop_list(id, 0, slots) && std::find(slots.begin(), slots.end(), slot) != slots.end() &&
                read_shop_list(id, slot, parts) &&
                (!part || std::find(parts.begin(), parts.end(), part) != parts.end());
        };
        if (trainer_owns_nitro || (!catalog_paint && !listed()) || !vehicle_part(vehicle, slot, previous)) {
            auto result = read_shop(vehicle);
            result.status = trainer_owns_nitro ? "Turn off the Vehicle tab's Nitro toggle before fitting nitrous." :
                "This part is no longer available for the vehicle's current kit.";
            result.outcome = ShopOutcome::Warning;
            publish_shop(std::move(result));
            return;
        }
        if (previous == part) {
            auto result = read_shop(vehicle);
            result.status = part ? "That part is already fitted." : "That slot is already empty.";
            publish_shop(std::move(result));
            return;
        }
        if (previous) invoke<void>(mod_remove, vehicle, previous);
        if (part) invoke<void>(mod_add, vehicle, part, false);
        pending_shop_fit = PendingShopFit{vehicle, id, slot, previous, part, GetTickCount64() + 400};
    })) return true;
    shop_busy.store(false);
    return false;
}

bool fit_vehicle_shop_part(std::uint32_t slot, std::uint32_t part) { return queue_shop_fit(slot, part, false); }

std::shared_ptr<const std::vector<PaintColor>> vehicle_paint_colors() {
    const std::lock_guard lock(shop_mutex);
    return paint_result;
}

bool fit_vehicle_paint(const PaintColor& paint) { return paint.id && queue_shop_fit(paint.slot, paint.id, true); }

bool available(Toggle feature) noexcept {
    if (!handlers({player, exists})) return false;
    switch (feature) {
    case Toggle::NoRagdoll: return handlers({ragdoll});
    case Toggle::Invisible: return handlers({set_entity_visible});
    case Toggle::VehicleInvisible: return handlers({current_vehicle, set_entity_visible});
    case Toggle::EntityGravity: return handlers({set_entity_has_gravity});
    case Toggle::AutoHeal: return handlers({get_entity_health, get_entity_max_health, set_entity_health});
    case Toggle::NoDamage: return handlers({set_entity_can_be_damaged});
    case Toggle::FreezePosition: return handlers({freeze});
    case Toggle::NoCollision: return handlers({collision});
    case Toggle::OnlyPlayerDamage: return handlers({only_player_damage});
    case Toggle::InfiniteBreath: return handlers({set_ped_max_time_underwater});
    case Toggle::BulletproofTyres: return handlers({current_vehicle, tyres}) && executable(0x0515D910);
    case Toggle::VehicleInvincible:
        return handlers({current_vehicle, set_entity_invincible, set_vehicle_strong,
            set_vehicle_tyres_can_burst, set_vehicle_can_be_visibly_damaged});
    case Toggle::AutoRepair:
        return handlers({current_vehicle, set_vehicle_fixed, get_vehicle_body_health,
            tracker_burst_check, tracker_tyre_fix});
    case Toggle::Noclip: return handlers({current_vehicle, freeze, is_frozen, collision, collision_disabled,
        velocity, coordinates, move, heading_get, camera_rotation});
    case Toggle::Nitro: return handlers({current_vehicle, mod_add, mod_remove, nitro_fill}) &&
        executable(0x007BA630) && executable(0x04E681D0) && executable(0x01244DC0);
    default: return false;
    }
}
bool enabled(Toggle feature) noexcept {
    const auto index = static_cast<std::size_t>(feature);
    return index < count && desired[index].load();
}
bool set_enabled(Toggle feature, bool value) {
    if (!available(feature)) return false;
    auto action = [feature, value] {
        const auto index = static_cast<std::size_t>(feature);
        desired[index].store(value);
        if (!value) restore_one(feature);
        tick();
        if (feature == Toggle::Nitro) return value ? (!desired[index].load() ? Text::NitroFailed :
            nitro.phase == Nitro::Phase::Active ? Text::NitroApplied : Text::NitroPending) : Text::VehicleActionSent;
        if (feature == Toggle::Noclip && value)
            return applied[index].active ? Text::NoclipEnabled : Text::NoclipWaiting;
        if (feature == Toggle::InfiniteBreath && value)
            return applied[index].active ? Text::ModifiersApplied : Text::ModifierWaiting;
        return !value || applied[index].active ? Text::ModifiersApplied :
            ((feature == Toggle::BulletproofTyres || feature == Toggle::VehicleInvincible) ?
                Text::VehicleRequired : Text::ModifierWaiting);
    };
    // Turning off a temporary modifier must remain possible during a teleport/cash operation.
    if (!value) return queue([action] { game_features::report_status(action()); });
    return game_features::queue_action(Text::ActionQueued, std::move(action));
}
bool armour_available() noexcept { return handlers({player, armour_max, armour_set}); }
bool refill_armour() {
    if (!armour_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const auto ped = invoke<Ped>(player, 0);
        if (!ped.IsValid()) return Text::LocalPlayerNotReady;
        int parts{};
        for (int part = 0; part < 6; ++part) {
            const auto maximum = invoke<float>(armour_max, ped, part);
            if (!std::isfinite(maximum) || maximum <= 0) continue;
            invoke<void>(armour_set, ped, maximum, part);
            ++parts;
        }
        gta6master_log::write("Armour refill requested for " + std::to_string(parts) + " body parts.");
        return parts ? Text::ArmourSent : Text::ArmourUnavailable;
    });
}
bool tracker_available() noexcept {
    return handlers({player, current_vehicle, exists, mod_remove}) &&
        executable(0x007BA630) && executable(0x04E681D0);
}
bool tracker_pending() noexcept { return tracker_is_pending.load(std::memory_order_acquire); }
bool remove_vehicle_tracker() {
    if (!tracker_available() || tracker_pending()) return false;
    return game_features::queue_action(Text::TrackerQueued, [] {
        if (tracker_is_pending.load(std::memory_order_acquire)) return Text::TrackerBusy;
        const auto ped = invoke<Ped>(player, std::int32_t{0});
        if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
        const auto vehicle = invoke<Entity>(current_vehicle, ped, false);
        if (!vehicle.IsValid() || !invoke<bool>(exists, vehicle)) return Text::VehicleRequired;
        TrackerPart part{};
        const auto scan = scan_tracker(vehicle, part);
        if (scan == TrackerScan::Absent) return Text::TrackerNotPresent;
        if (scan == TrackerScan::NotRemovable) return Text::TrackerNotRemovable;
        if (scan != TrackerScan::Found) return Text::TrackerUnconfirmed;
        std::uint32_t id{};
        if (!vehicle_entity_id(vehicle, id)) return Text::TrackerUnconfirmed;
        const auto now = GetTickCount64();
        tracker_removal = {ped, vehicle, id, part.id, 1, now, now, now};
        invoke<void>(mod_remove, vehicle, part.id);
        tracker_is_pending.store(true, std::memory_order_release);
        gta6master_log::write("Tracker removal submitted. part=" + std::to_string(part.id) +
            ", vehicle id=" + std::to_string(id));
        return Text::TrackerPending;
    });
}
bool ped_spawn_available() noexcept {
    return handlers({player, exists, coordinates, heading_get, model_is_ped, model_request,
        model_loaded, model_release, create_ped, delete_entity, is_entity_a_ped});
}
bool ped_spawn_pending() noexcept {
    return ped_spawn_pending_state.load(std::memory_order_acquire);
}
std::size_t spawned_ped_count() noexcept {
    return spawned_ped_count_state.load(std::memory_order_acquire);
}
bool spawn_ped(std::string_view model_key_hex) {
    std::uint64_t model{};
    if (!parse_model_key(model_key_hex, model)) {
        game_features::report_status(Text::PedSpawnInvalidModelKey);
        return false;
    }
    if (!ped_spawn_available() || ped_spawn_pending()) return false;
    return game_features::queue_action(Text::ActionQueued, [model] {
        const auto ped = invoke<Ped>(player, 0);
        return begin_ped_spawn(model, ped);
    });
}
bool spawn_player_clone_available() noexcept {
    return ped_spawn_available() && handlers({model_get});
}
bool spawn_player_clone() {
    if (!spawn_player_clone_available() || ped_spawn_pending()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const auto ped = invoke<Ped>(player, 0);
        if (!ped.IsValid() || !invoke<bool>(exists, ped)) return Text::LocalPlayerNotReady;
        // The reference trainer reads this model key as a raw 64-bit Native result.
        // The SDK convenience wrapper returns only the low 32-bit Hash.
        const auto model = invoke<std::uint64_t>(model_get, ped);
        return begin_ped_spawn(model, ped);
    });
}
bool delete_spawned_peds() {
    if (!ped_spawn_available()) return false;
    return game_features::queue_action(Text::ActionQueued, [] {
        const bool cancelled_pending_spawn = ped_spawn_work.active;
        if (cancelled_pending_spawn) release_ped_spawn_model();
        if (spawned_peds.empty())
            return cancelled_pending_spawn ? Text::PedSpawnCancelled : Text::PedSpawnNothingToDelete;
        remove_tracked_peds();
        return spawned_peds.empty() ? Text::PedSpawnCleanupDone : Text::PedSpawnCleanupUnconfirmed;
    });
}
std::optional<float> current_vehicle_speed_kmh() noexcept {
    const auto speed_mps = vehicle_speed_mps.load(std::memory_order_acquire);
    if (!std::isfinite(speed_mps) || speed_mps < 0.0f) return std::nullopt;
    return speed_mps * 3.6f;
}
std::optional<VehicleEngineCondition> current_vehicle_engine_condition() noexcept {
    const auto current = vehicle_engine_current.load(std::memory_order_acquire);
    const auto maximum = vehicle_engine_maximum.load(std::memory_order_acquire);
    if (!std::isfinite(current) || !std::isfinite(maximum) || maximum <= 0.0f || current < 0.0f)
        return std::nullopt;
    return VehicleEngineCondition{current, maximum};
}
void set_menu_window(void* window) noexcept { menu_window.store(static_cast<HWND>(window)); }
void set_noclip_speed(float speed) noexcept {
    if (std::isfinite(speed)) noclip_speed.store(std::clamp(speed, 1.0f, 100.0f));
}
void tick() {
    if (stopping) return;
    verify_shop_fit();
    paint_load_tick();
    ped_spawn_tick();
    teleport_tick();
    const auto menu = menu_window.load(std::memory_order_acquire);
    const bool menu_visible = menu && IsWindowVisible(menu);
    Ped ped{};
    Entity vehicle{};
    if (menu_visible) {
        ped = invoke<Ped>(player, 0);
        vehicle = ped.IsValid() ? invoke<Entity>(current_vehicle, ped, false) : Entity{};
    }
    vehicle_speed_tick(vehicle);

    bool needed = false;
    for (std::size_t i = 0; i < count; ++i) needed |= desired[i].load() || applied[i].active;
    needed |= nitro.phase != Nitro::Phase::Idle;
    needed |= tracker_is_pending.load(std::memory_order_acquire);
    if (!needed) return;
    if (!ped.IsValid()) ped = invoke<Ped>(player, 0);
    if (ped.IsValid() && !vehicle.IsValid()) vehicle = invoke<Entity>(current_vehicle, ped, false);
    tracker_tick(ped, vehicle);
    auto_repair_tick(vehicle);
    nitro_tick(vehicle);
    infinite_breath_tick(ped);
    for (std::size_t i = 0; i < count; ++i) {
        const auto feature = static_cast<Toggle>(i);
        if (feature == Toggle::Nitro || feature == Toggle::InfiniteBreath) continue;
        const auto target = (feature == Toggle::BulletproofTyres || feature == Toggle::VehicleInvincible ||
            feature == Toggle::VehicleInvisible) ? vehicle :
            (feature == Toggle::Noclip && vehicle.IsValid() ? vehicle : ped);
        auto& state = applied[i];
        if (!desired[i].load() || !(state.entity == target)) restore_one(feature);
        if (!desired[i].load() || !target.IsValid() || !invoke<bool>(exists, target)) continue;
        if (!state.active) {
            if (!capture(feature, target, state)) continue;
            if (feature == Toggle::Noclip) game_features::report_status(Text::NoclipEnabled);
        }
        if (feature != Toggle::Noclip && feature != Toggle::Nitro &&
            feature != Toggle::InfiniteBreath) {
            const auto now = GetTickCount64();
            if (state.last_apply && now - state.last_apply < 750) continue;
            state.last_apply = now;
        }
        switch (feature) {
        case Toggle::NoRagdoll: invoke<void>(ragdoll, target, false); break;
        case Toggle::Invisible: invoke<void>(set_entity_visible, target, false); break;
        case Toggle::VehicleInvisible: invoke<void>(set_entity_visible, target, false); break;
        case Toggle::EntityGravity: invoke<void>(set_entity_has_gravity, target, false); break;
        case Toggle::AutoHeal: {
            const auto current = invoke<std::int32_t>(get_entity_health, target);
            const auto maximum = invoke<std::int32_t>(get_entity_max_health, target, false);
            if (maximum > 0 && current < maximum)
                invoke<void>(set_entity_health, target, maximum, native_invoker::Entity{}, false, false);
            break;
        }
        case Toggle::NoDamage: invoke<void>(set_entity_can_be_damaged, target, false); break;
        case Toggle::FreezePosition: invoke<void>(freeze, target, true); break;
        case Toggle::NoCollision: invoke<void>(collision, target, false, false, false); break;
        case Toggle::OnlyPlayerDamage: invoke<void>(only_player_damage, target, true); break;
        case Toggle::BulletproofTyres: invoke<void>(tyres, target, false); break;
        case Toggle::VehicleInvincible: {
            const auto now = GetTickCount64();
            if (!vehicle_invincibility_last_apply || now - vehicle_invincibility_last_apply >= 750) {
                invoke<void>(set_entity_invincible, target, true);
                invoke<void>(set_vehicle_strong, target, true);
                invoke<void>(set_vehicle_tyres_can_burst, target, false);
                invoke<void>(set_vehicle_can_be_visibly_damaged, target, false);
                vehicle_invincibility_last_apply = now;
            }
            break;
        }
        case Toggle::AutoRepair: break;
        case Toggle::Noclip: noclip_tick(target); break;
        default: break;
        }
    }
}
void restore() {
    if (ped_spawn_work.active) release_ped_spawn_model();
    if (!spawned_peds.empty() && handlers({exists, delete_entity})) remove_tracked_peds();
    restore_nitro(); // Requests are game-owned; they can finish after this DLL unloads.
    if (teleport_active.load()) finish_teleport(Text::TeleportCancelled);
    for (std::size_t i = 0; i < count; ++i) {
        desired[i].store(false);
        restore_one(static_cast<Toggle>(i));
    }
    stopping = true;
}
bool teleport_available() noexcept {
    return handlers({player, exists, current_vehicle, coordinates, move, focus, clear_focus,
        collision_request, collision_ready, ground_query});
}
bool teleport_busy() noexcept { return teleport_active.load(); }
bool teleport_undo_available() noexcept { return has_teleport_undo.load(std::memory_order_acquire); }
bool undo_teleport(Ped ped, Entity entity) {
    if (!last_teleport.available || teleport_active.load() || !(ped == last_teleport.ped) ||
        !(entity == last_teleport.entity) || !invoke<bool>(exists, entity)) return false;
    const auto destination = last_teleport;
    auto result = Teleport{};
    result.ped = ped;
    result.entity = entity;
    result.target = destination.position;
    result.heading = destination.heading;
    result.ground = false;
    result.undo = true;
    result.started = GetTickCount64();
    teleport = result;
    invoke<void>(focus, result.target, Vector3{});
    invoke<void>(collision_request, result.target);
    teleport_active.store(true);
    game_features::report_status(Text::TeleportLoading);
    return true;
}
Text begin_teleport(Ped ped, Entity entity, Vector3 position, float heading, bool ground) {
    if (teleport_active.load()) return Text::TeleportBusy;
    if (!teleport_available() || !ped.IsValid() || !entity.IsValid() || !finite(position) || !std::isfinite(heading))
        return Text::ActionFailed;
    teleport = {};
    teleport.ped = ped;
    teleport.entity = entity;
    teleport.target = position;
    teleport.heading = heading;
    teleport.ground = ground;
    teleport.started = GetTickCount64();
    teleport.origin = invoke<Vector3>(coordinates, entity, true);
    teleport.origin_heading = invoke<float>(heading_get, entity);
    teleport.origin_valid = finite(teleport.origin) && std::isfinite(teleport.origin_heading);
    invoke<void>(focus, position, Vector3{});
    invoke<void>(collision_request, position);
    teleport_active.store(true);
    return Text::TeleportLoading;
}
bool cancel_teleport() {
    if (!ready() || !teleport_active.load()) return false;
    return queue([] { if (teleport_active.load()) finish_teleport(Text::TeleportCancelled); });
}
} // namespace trainer_features
