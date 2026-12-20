#pragma once
#include "i18n.hpp"
#include "native_invoker.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vehicle_spawn {
bool available() noexcept;
bool seat_available() noexcept;
bool unlocked_spawn_available() noexcept;
bool unlock_current_vehicle();
bool unlock_pending() noexcept;
bool warp_nearest_available() noexcept;
bool warp_nearest_pending() noexcept;
bool warp_into_nearest_vehicle();
bool nearby_vehicle_enumeration_available() noexcept;
bool nearby_vehicles(float x, float y, float z, float radius, bool skip_current,
    std::vector<native_invoker::Entity>& result);
bool engine_condition(native_invoker::Entity vehicle, float& current, float& maximum) noexcept;
bool busy() noexcept;
// Counts spawns that produced a vehicle; last_spawned_preset() is the preset used by the latest one.
std::uint32_t spawned_vehicle_serial() noexcept;
std::size_t last_spawned_preset() noexcept;
// Deletes the vehicle from the latest successful spawn, if it still exists.
bool delete_last_spawned_available() noexcept;
bool delete_last_spawned_vehicle();
// Hides the player character during the photo session so it is not in the pictures.
bool set_player_hidden(bool hidden);
// Puts the photographed vehicle back on its wheels on the ground.
bool settle_last_spawned_vehicle();
std::size_t preset_count();
// Index 0 copies the occupied model; indices 1..N use the embedded catalog.
const char* preset_name(std::size_t index, i18n::Language language);
const char* preset_internal_name(std::size_t index);
std::string model_name(std::uint64_t model);
std::size_t preset_category(std::size_t index) noexcept;
bool preset_matches(std::size_t index, std::string_view search);
std::size_t category_count() noexcept;
i18n::Text category_name(std::size_t category) noexcept;
bool runtime_catalog_available() noexcept;
bool runtime_catalog_refresh_pending() noexcept;
std::size_t runtime_catalog_count();
bool refresh_runtime_catalog();
[[nodiscard]] bool collect_nearby_vehicle_models_available() noexcept;
bool collect_nearby_vehicle_models();
bool spawn(std::size_t preset, float distance, bool enter_when_ready = false, bool unlock_when_ready = false,
    bool photo = false, float photo_heading_degrees = 90.0f);
bool cancel();
void tick(); // Script thread only.
void shutdown(); // Script thread only; submitted requests remain owned by the game.
}
