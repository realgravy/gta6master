#pragma once

#include "i18n.hpp"
#include "native_invoker.hpp"
#include <cstdint>
#include <optional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace trainer_features {

enum class Toggle {
    NoRagdoll, Invisible, AutoHeal, NoDamage, FreezePosition, NoCollision, OnlyPlayerDamage,
    InfiniteBreath, BulletproofTyres,
    VehicleInvincible, AutoRepair, Noclip, Nitro, VehicleInvisible, EntityGravity, Count
};
struct alignas(16) Vector3 { float x{}, y{}, z{}, reserved{}; };
struct VehicleEngineCondition { float current{}, maximum{}; };
struct ShopPart {
    std::uint32_t id{};
    std::optional<std::uint32_t> rgb;
};
struct ShopSlot {
    std::uint32_t id{}, fitted{};
    bool readable{};
    std::vector<ShopPart> parts;
};
enum class ShopOutcome { Info, Success, Warning };
struct VehicleShop {
    native_invoker::Entity vehicle{};
    std::uint32_t entity_id{};
    std::uint64_t model{};
    std::string status;
    ShopOutcome outcome{ShopOutcome::Info};
    std::vector<ShopSlot> slots;
};

std::shared_ptr<const VehicleShop> vehicle_shop_snapshot();
bool vehicle_shop_busy() noexcept;
bool read_vehicle_shop();
bool fit_vehicle_shop_part(std::uint32_t slot, std::uint32_t part); // part 0 empties the slot.

// The game's own paint items that have a color. There is no native that sets an RGB color directly.
inline constexpr std::uint32_t primary_paint_slot = 0xFDB508CB;
inline constexpr std::uint32_t secondary_paint_slot = 0x96853611, secondary_paint_slot_alt = 0x32A87BF6;
struct PaintColor { std::uint32_t id{}, slot{}, rgb{}; };
// Null until the first vehicle read has loaded them; empty if the game's catalog could not be read.
std::shared_ptr<const std::vector<PaintColor>> vehicle_paint_colors();
bool fit_vehicle_paint(const PaintColor& paint);

bool available(Toggle feature) noexcept;
bool enabled(Toggle feature) noexcept;
bool set_enabled(Toggle feature, bool value);
bool armour_available() noexcept;
bool refill_armour();
bool tracker_available() noexcept;
bool tracker_pending() noexcept;
bool remove_vehicle_tracker();
bool ped_spawn_available() noexcept;
bool spawn_ped(std::string_view model_key_hex);
bool spawn_player_clone_available() noexcept;
bool spawn_player_clone();
bool ped_spawn_pending() noexcept;
std::size_t spawned_ped_count() noexcept;
bool delete_spawned_peds();
void set_menu_window(void* window) noexcept;
void set_noclip_speed(float speed) noexcept;
std::optional<float> current_vehicle_speed_kmh() noexcept;
std::optional<VehicleEngineCondition> current_vehicle_engine_condition() noexcept;
void tick(); // Game script thread only.
void restore(); // Game script thread only.

bool teleport_available() noexcept;
bool teleport_busy() noexcept;
bool teleport_undo_available() noexcept;
bool undo_teleport(native_invoker::Ped ped, native_invoker::Entity entity);
i18n::Text begin_teleport(native_invoker::Ped ped, native_invoker::Entity entity,
    Vector3 position, float heading, bool ground);
bool cancel_teleport();

} // namespace trainer_features
