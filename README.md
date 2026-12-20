# GTAVI Master

English | [简体中文](README.zh-CN.md)

## What's new in this fork

This fork of [oakboat/gta6master](https://github.com/oakboat/gta6master) adds a Current Vehicle tab for fitting parts and paint, vehicle pictures in the vehicle spawn menu, and a few quality-of-life changes.

### Current Vehicle tab

Change the parts and paint of the vehicle you are sitting in.

![Current Vehicle tab with the color picker open, and the car painted green](docs/current-vehicle-green.jpg)

![The same car after picking blue and clicking Apply Color](docs/current-vehicle-blue.jpg)

1. Sit in a vehicle and click **Read Current Vehicle**. Click it again whenever you change vehicles; a part chosen for the old vehicle is refused.
2. Click a category such as **Body**, **Lights** or **Wheels & Tires** to open it, then click an item in it.
3. Pick a part from the list and click **Fit Part**. To empty the slot, pick **None** at the top of the list and click **Remove Part**.
4. Check the message at the top. Green means the part was fitted or removed and verified. Yellow means it did not take.

**Paint Color.** Pick a primary or secondary color and click **Apply Color**. The game has no way to set an exact color, so the trainer fits the closest of the game's own paints.

**Arranging the categories**

- **Move a category:** hold the mouse button on it, drag it onto another category and let go. It takes that place, and the order is saved.
- **Reset Order** appears once you have moved a category. It puts the categories back in alphabetical order.
- **Ascending / Descending:** the arrow button sorts the lists A to Z or Z to A, and the choice is saved. Once you have arranged the categories yourself, it only sorts the items and parts inside them.
- **Hide unavailable** leaves out slots and categories this vehicle has no parts for. They are grayed out otherwise. This is saved too.

Turn off the temporary Nitro toggle in the **Vehicle** tab before fitting a shop nitrous part. Plate text is limited to the game's own presets, under **Plates**. The live slot list, part labels and paint catalog are based on [Kerosene's mod shop research](https://kerosene.gg/research/vehicles/mod-shop-and-parts/) ([license](LICENSE-Kerosene.txt)).

### Vehicle pictures

![Vehicle tab: vehicle list on the left, in-game picture of the selected vehicle on the right](docs/vehicle-tab.png)

![Photo run options: picture distance, angle and rotation, retake and start buttons](docs/photo-run-options.png)

- **Vehicle pictures beside the list.** The vehicle tab lists the vehicles that match the category and search on the left and shows a picture of the selected one on the right. Vehicles without a picture are greyed out. Double-click a vehicle to spawn it.
- **Automatic photo run.** **Take pictures of all listed vehicles** spawns each vehicle ahead of you at the chosen **Picture distance** (5–30 m, 10 m by default) and **Picture angle** (side facing left or right, front, rear, front corners, or any rotation), sets it on its wheels on the ground, hides your character, takes the picture and removes the vehicle again, about 4 seconds per vehicle. Tick **Retake existing pictures** to replace old ones. A small panel at the top of the game window shows progress (for example *3 of 10, 7 left*); it is hidden for the moment each picture is taken, so it never appears in the pictures. Press **Esc** or open the menu to stop the run.
- **Pick which vehicles to photograph.** Ctrl-click or Shift-click vehicles in the list to select several; the count shows under the list. The photo run then takes only the selected vehicles (even ones that already have a picture), and with nothing selected it takes every listed vehicle. **Delete picture** moves the selected vehicles' pictures (or the previewed one) to the Recycle Bin.
- **Manual pictures.** **Take picture** / **Retake picture** saves the current game view for the selected vehicle, and a picture is taken automatically after spawning a vehicle that has none. You can also drop your own PNG, JPG or BMP files into `%LOCALAPPDATA%\gta6master\vehicle_pictures`, named after the model's internal name (for example `buffalo.jpg`).
- **New default keys.** **Insert** or **Home** opens the menu, **End** teleports to the map waypoint.
- **Automatic injection.** The loader injects into `vodka.exe` by itself about 8 seconds after its window appears (**Options → Inject into vodka.exe automatically**). It refuses Explorer, settings windows and launchers, and its title shows the build date and version.

gta6master is an open-source GTA VI single-player trainer for Windows x64. The current Native runtime targets Scarlett `1.0.2.1` under VIctory. The loader attaches the accompanying `gta6master.dll` to the VIctory runner that owns the selected game window. The trainer draws its menu in a separate Win32/D3D11 window alongside VIctory's F1 and F3 panels.

### Known issues

- **F7 camera switch (game/runner bug, not this trainer):** pressing F7 to switch between first and third person can get the camera stuck in one view, and pressing F7 again does not switch it back. Reloading the save restores the camera. Avoid F7 before a photo run, since the pictures are taken from the normal third-person view.

## Running the trainer

The archive includes a Chinese quick-start guide covering player controls, language selection, updates, and troubleshooting. [Usage guide](使用说明.txt)

1. Start VIctory and enter Story Mode. Run `gta6master.exe` with `gta6master.dll` in the same folder.
2. Select the game window and click **Inject DLL**. With **Options → Inject into vodka.exe automatically** (on by default), the loader injects into `vodka.exe` by itself about eight seconds after its window appears, once per game process. The loader title shows the build date and version. Explorer, settings windows and launchers are refused. If you have multiple windows, use the title and PID to select the right one.
3. Return to the game and press **Insert** or **Home** to open the menu (**End** teleports to the map waypoint). Drag the title bar to move it; the menu remembers the position, and **Settings > Reset Window Position** centers it again. The **Settings** tab lets you rebind the two menu keys and waypoint teleport key. **Esc** closes the menu, and the menu keeps that key press from reaching the game.
4. To unload the trainer while VIctory keeps running, select the loaded instance and click **Unload DLL**.

The menu scales with Windows DPI and available screen space. Feature pages scroll independently, the tab bar remains navigable on narrower windows, and gameplay controls are grouped under section headings. A fixed footer keeps the latest action status visible while scrolling.

The loader refreshes every 2.5 seconds. Click **Refresh** to update the list immediately. The loader identifies VIctory by the runner executable name, so window titles such as `Americas | VIctory` work with the expected executable name.

The CLI provides the same operations.

```powershell
.\gta6master-cli.exe list
.\gta6master-cli.exe attach <PID>
.\gta6master-cli.exe detach <PID>
```

## Interface language

In the loader, use **Language** (中文界面为 **语言**) to select **System default**, **English**, or **简体中文**. The loader updates immediately and saves the selection for your Windows account. The in-game menu applies it the next time you open the menu.

**System default** follows the Windows display language and falls back to English for unsupported languages. The in-game menu also falls back to English if neither Microsoft YaHei nor SimSun is available. The language setting covers the built-in interface. Command-line output, diagnostic details, and Lua script text appear in their original language.

The translation catalog stores both languages for each built-in string. Keep format placeholders and the ImGui identifier after `###` consistent across translations. [Translation catalog](src/translations.inc)

## Features

User feedback (2026-11-30): health and vehicle spawning work. The vehicle repair, tracker removal, and teleport undo added in this pass still need in-game testing.

- **Session** displays the game process ID and log file path.
- **Logs** shows recent runtime messages.
- **Player** provides invincibility, stamina restoration and unlimited stamina, clearing the wanted level, setting wanted levels 0–5 by clearing first and then raising, setting the maximum level 0–6, never wanted, the reference trainer's 18 m/s vertical Ped launch, and teleporting to an active map waypoint. It can bring the second story character to the player or move the player/current vehicle to that character when its entity is in the playable area. Native calls run on the game's script thread.
- **Wanted level** displays the current level read back asynchronously from the game and can set levels 0–6, clear stars, change the maximum level or enable never wanted. Reference trainer switches also disable the wanted system or make everyone/police ignore the current player. Native queries run on the game script thread.
- **Health** on the **Player** tab shows the current and maximum health while the tab is open. **Restore health** uses the current maximum and reads health back after applying it. The maximum-health control uses the reference trainer's 100–10,000 range and sets maximum and current health together. Health recharge multiplier can be set from 0x to 20x.
- **Player protection and movement** provides the reference PC menu's composite invincibility flow, six-part armour refill, six vital controls, a Scarlett Focus-meter drain lock, drunk and on-foot first-person camera effects, blood/wetness cleanup, special-ability activation and disable controls, one-shot kill and teleport-to-hit-point switches, auto-walk, fast run with a 0.2x–5x movement-rate control, no gravity, prevent ragdoll, invisibility, infinite breath and noclip. The Focus lock stops negative updates for the matching Scarlett 1.0.2.1 Focus meter and leaves positive changes on the game's original path. The two hit switches poll the reference shooting/shape-test Native flow on the game script thread. Auto-walk repeats the reference trainer's one-second input request at its default 750 ms interval. Invincibility saves and restores the entity proof mask and damageability state, while reapplying entity invincibility. Fast run and no gravity reapply each script tick and reset when disabled, the character changes or the DLL unloads. Infinite breath reapplies the reference PC menu's underwater-time limit on the game script thread and sends the source's off value when disabled or unloaded. Close the menu for noclip movement: WASD, Space/Ctrl up/down, Shift for triple speed. It follows the camera and moves the occupied vehicle when applicable; movement pauses when the menu is open or the game loses focus. The extended-breath control was removed because the target's units and valid range remain unconfirmed.
- **Ped spawning** accepts a 64-bit game model key or clones the player's current model. The clone path reads the full 64-bit model key used by the reference trainer, then checks the target's Ped-model predicate, waits for streaming, and creates the Ped ahead of the player. It tracks up to eight returned entity handles and only deletes those handles during cleanup or unload. A Ped model catalogue is not included. The PC DLL's bodyguard relationships and task/loadout management are not included.
- **Attributes** applies four attribute ranks (0–100) for Lucia or Jason, criminal record levels (0–3), and relationship points (0–100). Ranks update the paired statistics; criminal records use staged transitions and confirm the resulting game level. Relationship changes also synchronize the grade. These controls affect character progress.
- **Add cash through inventory transaction** adds the entered amount (1–10,000,000) through game-owned reward requests in batches of at most 100,000. Each batch waits for the expected balance before continuing. A timeout stops processing without resubmitting; a request already sent can still complete.
- **Vehicle** shows read-only speed and engine condition, and provides repair, automatic repair with body/engine/tyre condition checks, reference fuel fill/empty/infinite controls, tracker removal, current-vehicle unlocking, engine start/stop/health reset, clean/max-dirt controls, one-shot and automatic upright, upward launch, adjustable forward-speed boost and stop, power/max-speed/steering controls, headlight modes and full beam, door-lock modes, opening/closing/breaking doors, hazard and interior lights, handbrake, burnout, alarm and seatbelt controls, tyre bursting, vehicle explosion/extinguishing, ownership marking, extras 0–14 with immediate readback, vehicle invisibility, and gravity control. Burnout is reapplied every 750 ms and is stopped when leaving or changing vehicles or unloading. Enable the speedometer overlay in the vehicle tab to keep a compact speed and engine-condition panel visible after closing the menu. The menu toggle keys can be changed in Settings. The overlay choice and mph/km/h unit are saved for the current Windows user. Repair checks eight tyre indices, fixes burst tyres and reads them back. Tracker removal checks the installed part, removable flag, and post-request component state with a bounded retry count. Unlock checks the door-lock state and hotwire flags after submitting changes. Enter the vehicle before using these actions.
- **Vehicle resources** provides bulletproof tyres and a nitro kit with continuous refill. Nitro uses the game's existing controls; installation is confirmed by reading the fitted part. Leaving/changing vehicles, disabling the switch or unloading requests restoration of the original part. No replacement is repeatedly queued after a failure.
- Fuel fill, empty and infinite controls reproduce the reference Lab calls to the SDK's unnamed `0x27AF2B2CB362AC7B(vehicle, float)` wrapper. There is no fuel readback path, so these controls report a request rather than a confirmed fuel change.
- **Vehicle spawning** embeds 329 candidate models with 24 established categories plus Other, case-insensitive display/internal-name search, and copying the occupied vehicle's model or nearest vehicle when on foot. It can also collect 64-bit model keys from vehicles within 150 metres into the runtime list. Filtering preserves the selection; check **Selected** before spawning. Missing display names use internal names, and no external catalog file is required. Select an open space 1–50 metres ahead and click **Spawn vehicle ahead**. The game checks model validity and vehicle type, then loads the model before submitting one creation request and observing new matching vehicles nearby. Optional **Enter the spawned vehicle** and **Spawn unlocked** settings run only after a unique new vehicle is identified and read back the driver seat, door-lock state, and hotwire flags. **Stop waiting** releases the model request and stops observation; an accepted creation request may still complete. Copying a model does not copy modifications or damage. The 329 entries have not each been verified in-game; boats and aircraft need suitable locations, and trailers/trains may need a separate creation flow.
- **Vehicle pictures**: the vehicle spawn section lists the vehicles that match the current category and search on the left, and shows a picture of the selected vehicle on the right. Vehicles without a picture yet are greyed out. Double-click a vehicle to spawn it. Pictures are taken from the game itself: with **Take a picture after spawning a vehicle that has none** switched on (the default), the menu hides for a moment about two seconds after a spawn and saves the game view as that vehicle's picture. **Take picture** / **Retake picture** saves the current view for the selected vehicle, so point the camera at the vehicle first. **Take pictures of all listed vehicles** fills in every missing picture for the current category and search by itself: the menu closes, and each vehicle is spawned ahead of the player, photographed about two seconds later and deleted again (roughly four seconds per vehicle). Stand in a wide, flat open area and keep the game window in front; opening the menu stops the run. Vehicles the game refuses to create are skipped. Pictures are stored as `%LOCALAPPDATA%\gta6master\vehicle_pictures\<internal name>.png`; you can also put your own PNG, JPG or BMP files there, named after the model's internal name shown in the tooltip (for example `buffalo.jpg`). The newest file wins when several share a name, and the folder is rescanned every two seconds.
- **Weapons** lets you search by name or filter by category, request a weapon for the current character, and equip a selected weapon the character already owns. Equip checks ownership and reads the active weapon back. The page also provides reference weapon collections and a five-second-interval scan that reapplies the collection with the most listed weapons, ammo-by-type, current-weapon refill, filling the best weapon's clip, periodic refill, separate infinite-ammo and infinite-ammo-clip switches, dropping the current weapon, removing all ammo, hiding carried weapons and keeping weapons on death.
- **Stamina multipliers** on **Player** controls depletion and recharge from 0x to 5x. Current stamina is displayed alongside health. Use **Restore original multipliers** to undo the override.
- **Unlimited stamina** reapplies the reference trainer's maximum-stamina restore call every 0.75 seconds to the current character. Turning it off stops the periodic refills so stamina drains normally again.
- **Player → No Focus drain** stops negative updates to the current Focus meter on Scarlett `1.0.2.1`. It does not refill Focus or change the maximum Focus rank. Turn it off to resume normal consumption. Static analysis and a hook test cover this implementation; Story Mode behavior still needs in-game confirmation.
- **Map** provides waypoint teleportation and clearing, automatic teleport when a waypoint moves at least 2 metres, undo, forward/up/down steps, manual coordinate teleportation, heading adjustment and named saved locations. Coordinates can be copied asynchronously from the current target. Saving the same name updates its position and heading. Select a location to return to it or delete it. Locations are stored at `%LOCALAPPDATA%\gta6master\locations.txt` and shared between trainer sessions.
- **World area and effects** provides reference actions to clear the area, put out fires, repair, launch or explode nearby vehicles within a selectable 5–300 metre radius around the player, adjust traffic/pedestrian density, make random peds flee, suppress random police/train/boat spawning, pause the game, apply the PC reference menu's Blackout toggle, set gravity level, request random weather or clear weather overrides, and control wind direction, explosions ahead, camera shake, timecycle strength, screen effects and radio station skipping. Nearby-vehicle actions validate pool slots and entity handles and cap each request at 512 vehicles.
- **Teleport loading** requests destination collision over several script updates, checks readiness and then applies coordinates and heading. Waypoints query ground height; saved locations keep their recorded height. Teleport can be cancelled, times out after 12 seconds, and stops on a character/vehicle change. Completion clears the streaming focus and checks the resulting coordinates. **Undo last teleport** returns the same character and entity to the position and heading saved before the last successful teleport.
- **World** provides hour/minute controls, one-hour steps, six time presets, selected-time hold, system-clock synchronization, direct game-clock pause, clock-speed adjustment, slow motion from 0.1x to 1x, and weather selection from the game's loaded weather list with a hold toggle. The clock-pause option uses the target `PAUSE_CLOCK`/`_IS_CLOCK_PAUSED` Native pair with readback and conditional restoration. PC sleep-stage clock release/re-freeze behavior is not included. Unknown weather types are identified by their hash. Restore buttons return speed and weather to their previous settings.
- **Scripts** loads local Lua files that can add custom tabs, call game Natives, and switch built-in trainer options. The archive includes [quick actions](examples/quick_actions.lua), [Native invocation](examples/native_invoke.lua), a [player-position probe](examples/position_probe.lua), and a [trainer options](examples/trainer_options.lua) script.
- The DLL supports unloading and reloading through a dedicated stop event and `FreeLibraryAndExitThread`.

Temporary player and vehicle switches follow the current entity while the menu is hidden. Disabling, changing entity or unloading requests restoration of captured settings on the game script thread. A stalled script thread can prevent cleanup, which is recorded in the log. Cash and character progress changes persist as game changes rather than temporary switches. The PC modifier findings and this migration pass are documented in the [PC modifier review](analysis/pc-modifier-review.md). The Release build and existing smoke tests pass; the added game effects still need runtime verification. The full paint/mod catalogue is not included. [Vehicle spawn IDB analysis](analysis/vehicle-spawn-scarlett.md) · [Weapon acquisition IDB analysis](analysis/weapon-acquisition-scarlett.md)

## Lua scripting

Place Lua 5.4 source files in `%LOCALAPPDATA%\gta6master\scripts`, then select **Reload scripts** on the **Scripts** tab. Each `.lua` file can register one or more tabs. Script errors appear in the log and disable the affected script.

```lua
gta6master.register_tab("My menu", function(ui)
    ui.text("Single-player script example")
    if ui.button("Write to log") then
        gta6master.log("Menu button clicked")
    end
end)
```

Available controls are `ui.text`, `ui.button`, `ui.checkbox`, `ui.slider_int`, and `ui.separator`. Use `gta6master.on_tick(interval_ms, callback)` for tasks that run every 16 to 60,000 milliseconds, including while the menu is hidden. Use `gta6master.on_event(name, callback)` for `menu.open` and `menu.close`. The event callback receives the event name.

### Native calls

`gta6master.native.invoke(hash, signature, args, callback)` accepts a 64-bit hash as a Lua integer, a decimal string, or a hexadecimal string with a `0x` prefix. The script provides the signature. For example, `{ args = { "ped", "bool" }, returns = "void" }` describes arguments of the form `{ ped, true }`.

Supported types are `bool`, `int8/uint8`, `int16/uint16`, `int32/uint32`, `int64/uint64`, `float`, `double`, `pointer`, `string`, `guid`, `ped`, `entity`, and `vector3`. Pass pointer addresses as Lua integers or hexadecimal strings. The host passes string arguments as pointers to NUL-terminated buffers and returns `string` results as integer addresses. GUID, Ped, and Entity values use the array `{ low, high }` in both arguments and results. Indices `1` and `2` contain the low and high 64-bit Lua integers. Vector3 values use a three-number array. Each call can use up to 32 Native argument slots.

Queueing returns `true, request_id` on success or `nil, error` on failure. After execution the callback receives `true, result`, `true` for a `void` return, or `false, error`. [Native call example](examples/native_invoke.lua)

### Trainer options API

`gta6master.trainer` switches the menu's built-in on/off options and runs its one-off actions (the buttons) by name. It works from tab callbacks, timers, and events.

| Function | Result |
| --- | --- |
| `list()` | Array of every option name |
| `available(name)` | `true` when the option's game handlers are present |
| `enabled(name)` | `true` while the option is on |
| `set(name, enabled, ...)` | `true` when the request was accepted, otherwise `nil, error`. Holds take values (below) |
| `actions()` | Array of every action name |
| `action_args(name)` | The action's arguments, such as `"[radius 5-300, default 30]"` |
| `action_available(name)` | `true` when the action can run now |
| `run(name, ...)` | Runs an action with its arguments: `true` when accepted, otherwise `nil, error` |
| `catalog(kind)` | Names actions accept: `"weapons"`, `"ammo_types"`, `"weapon_collections"`, `"vehicles"`, `"locations"`, `"weather"` |
| `remove_tracker()`, `tracker_pending()` | The Remove tracker button (also the `remove_tracker` action), and whether a removal is in progress |

```lua
local trainer = gta6master.trainer
gta6master.on_tick(1000, function()
    if trainer.available("never_wanted") then trainer.set("never_wanted", true) end
end)
trainer.set("hold_clock", true, 12, 0)                 -- hold noon
trainer.run("spawn_vehicle", "current", 8, true)       -- the current model, 8 m away, and get in
trainer.run("acquire_weapon", trainer.catalog("weapons")[1], 100)
```

Most options and actions apply on the game script thread, so `set` and `run` only queue the work, and `enabled` reports a change once the game has applied it. Results are shown in the menu status and the log. Like the menu, the trainer runs one queued player action at a time: `set` and `run` return `nil, error` while another action, teleport, spawn, or cash transaction is pending, and the script can retry on a later tick. Requesting the state an option already has returns `true` without queuing anything, so a timer can reassert options cheaply. Switching an option on, or running an action, requires it to be available; switching an option off is always attempted. Unknown names and invalid arguments return `nil, error`, and nothing runs. [Trainer options example](examples/trainer_options.lua)

| Section | Options |
| --- | --- |
| Player | `invincibility`, `infinite_stamina`, `keep_vitals`, `disable_special_ability`, `one_shot_kill`, `teleport_gun`, `auto_walk`, `drunk_effect`, `first_person`, `fast_run`, `no_gravity`, `entity_no_gravity`, `no_ragdoll`, `invisible`, `infinite_breath`, `noclip`, `auto_heal`, `no_damage`, `freeze_position`, `no_collision`, `only_player_damage`, `infinite_focus` |
| Wanted level | `never_wanted`, `disable_wanted`, `everyone_ignore`, `police_ignore` |
| Teleport | `auto_waypoint` |
| Vehicle | `auto_repair`, `vehicle_invincible`, `vehicle_invisible`, `bulletproof_tyres`, `nitro`, `infinite_fuel`, `auto_upright`, `vehicle_no_gravity` |
| Weapons | `keep_weapons_on_death`, `auto_refill_ammo`, `infinite_ammo_clip`, `infinite_ammo` |
| World | `follow_system_clock`, `pause_clock`, `pause_game`, `blackout`, `random_peds_flee`, `traffic_density`, `pedestrian_density`, `ambient_density`, `random_police`, `random_trains`, `random_boats`, `hold_clock`, `hold_weather` |

`set("hold_clock", true, hour, minute)` holds a time; without the time it holds the current game time. `set("hold_weather", true, weather)` takes a name from `catalog("weather")` or a weather hash. Passing new values while a hold is on changes it. `infinite_focus` is applied by the menu thread, which owns its hook, within about 30 ms.

| Section | Actions |
| --- | --- |
| Teleport | `teleport_to_waypoint`, `undo_teleport`, `cancel_teleport`, `clear_waypoint`, `teleport_forward`, `teleport_up`, `teleport_down`, `teleport_to`, `set_heading`, `save_location`, `teleport_to_location`, `delete_location` |
| Weapons | `acquire_weapon`, `equip_weapon`, `set_ammo_by_type`, `give_weapon_collection`, `give_largest_weapon_collection`, `refill_current_weapon`, `fill_best_weapon_clip`, `drop_current_weapon`, `remove_all_ammo`, `hide_carried_weapons` |
| World | `set_clock`, `clock_add_hours`, `set_clock_speed`, `restore_clock_speed`, `set_time_scale`, `restore_time_scale`, `set_traffic_density`, `set_pedestrian_density`, `set_weather`, `restore_weather`, `random_weather`, `clear_weather_override`, `set_wind_direction`, `set_gravity_level`, `clear_area`, `stop_fires`, `repair_nearby_vehicles`, `launch_nearby_vehicles`, `explode_nearby_vehicles`, `set_camera_shake`, `stop_camera_shake`, `set_timecycle_strength`, `clear_screen_effects`, `skip_radio_station`, `explosion_ahead` |
| Player | `restore_health`, `restore_vitals`, `set_vital`, `set_max_health`, `set_health_recharge`, `set_opacity`, `clean_player`, `activate_special_ability`, `launch_upward`, `jump`, `suicide`, `extinguish_player`, `set_accuracy`, `set_sweat`, `set_move_rate`, `set_noclip_speed`, `refill_armour`, `clone_player`, `spawn_ped`, `delete_spawned_peds`, `restore_stamina`, `get_unstuck`, `bring_secondary_player`, `teleport_to_secondary_player`, `set_stamina_modifiers`, `reset_stamina_modifiers` |
| Wanted level and progress | `clear_wanted_level`, `set_wanted_level`, `set_max_wanted_level`, `add_cash`, `set_attributes`, `set_criminal_record`, `set_relationship` |
| Vehicle | `refresh_vehicle_catalog`, `collect_nearby_vehicle_models`, `spawn_vehicle`, `cancel_vehicle_spawn`, `repair_vehicle`, `burst_tyres`, `explode_vehicle`, `remove_tracker`, `unlock_vehicle`, `warp_into_nearest_vehicle`, `boost_vehicle`, `stop_vehicle`, `set_power_increase`, `set_max_speed`, `set_steer_bias`, `vehicle_engine`, `kill_engine`, `fill_fuel`, `empty_fuel`, `clean_vehicle`, `dirty_vehicle`, `upright_vehicle`, `launch_vehicle`, `mark_vehicle_owned`, `extinguish_vehicle`, `vehicle_handbrake`, `vehicle_burnout`, `vehicle_alarm`, `vehicle_seatbelt`, `vehicle_hazards`, `vehicle_interior_light`, `vehicle_fullbeam`, `set_vehicle_lights`, `set_door_lock`, `open_doors`, `close_doors`, `break_doors`, `toggle_extra` |

`action_args` lists each action's arguments and ranges, which match the menu's sliders. Optional arguments take the menu's defaults. While the menu's World tab is open, its density sliders set the multipliers again every frame, overriding `set_traffic_density` and `set_pedestrian_density`. The speedometer overlay and the Spawn button's "enter" and "unlocked" checkboxes are menu settings rather than game options: use `spawn_vehicle`'s arguments instead.

### Memory API

`gta6master.memory` provides asynchronous operations. Submission returns `true, request_id` or `nil, error`. An execution error reaches the callback as `false, error`.

| Function | Success callback |
| --- | --- |
| `find_pattern(module, section, pattern, callback)` | `callback(true, address)` |
| `read(address, type, callback)` | `callback(true, value)` |
| `write(address, type, value, callback)` | `callback(true)` |
| `read(address, "bytes", length, callback)` | `callback(true, data)` |
| `write(address, "bytes", data, callback)` | `callback(true)` |

`find_pattern` looks for a unique match in the readable regions of one PE section. Select `"game"` for the detected game image, `"self"` for the process's main executable, or provide the file name of a loaded module. For example, use `".text"` as the section and `"48 8B ?? 89"` as the pattern. Each `??` matches one byte. Patterns support up to 256 bytes. Zero matches and multiple matches produce separate errors.

Pass addresses as nonzero Lua integers, decimal strings, or hexadecimal strings with a `0x` prefix. Read and write support `bool`, `int8/uint8`, `int16/uint16`, `int32/uint32`, `int64/uint64`, `float`, `double`, and `pointer`. A `bool` occupies one byte and a pointer occupies eight bytes. Lua represents a `uint64` with its highest bit set as a signed integer with the same bit pattern. Raw transfers support 1 to 65,536 bytes in a Lua string, including embedded NUL bytes. Writes require writable, non-executable pages.

Pattern scans run on a dedicated worker. A separate memory worker processes reads and writes in submission order, and the Lua scheduler delivers the callbacks. Scans, memory transfers, and Native calls use separate queues. Chain dependent operations in their completion callbacks. The game can update the same data concurrently, so reads of several fields can reflect different game updates. Reloading scripts cancels their queued memory requests and drops their old callbacks. A write already in progress can still finish.

## Runtime and diagnostics

Logs are stored at `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. They include Native handler discovery, signature validation, hook installation, player Native checks, queueing, and unload status. A DLL logging thread writes to disk.

The Native runtime identifies Scarlett `1.0.2.1` using the PE timestamp and image size. It validates the Native stubs and script-update signatures before installing the MinHook hook. It resolves Native handlers from the PE exception directory and drains the Native queue from the hooked script-update function.

The menu alignment work uses explicit callbacks in the two reference projects and the matching ScriptHook VI SDK wrappers for Native names and parameters. It does not use gta6master's local Native analysis database to infer feature calls. Release build and automated menu/loader tests pass. No game runtime verification was performed.

## Building

GitHub Actions builds Windows x64 Release on pushes to `main`, pull requests targeting `main`, and manual runs. Open **Actions → Windows build**, select a successful run, and download **GTAVI-Master-windows-x64** from **Artifacts**. Extract the artifact to get the program ZIP, which includes the programs, usage guide, Lua examples, and licenses. The workflow uses `BUILD_TESTING=OFF`.

Install Visual Studio 2022 with the C++ desktop workload and CMake 3.24 or later. CMake builds Lua 5.4.8 statically. It verifies the dependency archives and uses local copies when present in the repository root.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
cmake -S . -B build/gta6master-package-build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=OFF
cmake --build build/gta6master-package-build --config Release --parallel
cmake --install build/gta6master-package-build --config Release --prefix build/gta6master-release
New-Item -ItemType Directory -Force build/gta6master-distribution
Copy-Item build/gta6master-release/gta6master.exe,build/gta6master-release/gta6master-cli.exe,build/gta6master-release/gta6master.dll,build/gta6master-release/README.md,build/gta6master-release/README.zh-CN.md,build/gta6master-release/LICENSE,build/gta6master-release/LICENSE-Dear-ImGui.txt,build/gta6master-release/LICENSE-MinHook.txt,build/gta6master-release/LICENSE-Lua-5.4.txt build/gta6master-distribution
New-Item -ItemType Directory -Force build/gta6master-distribution/examples
Copy-Item build/gta6master-release/examples/quick_actions.lua build/gta6master-distribution/examples
Copy-Item build/gta6master-release/examples/native_invoke.lua,build/gta6master-release/examples/position_probe.lua,build/gta6master-release/examples/trainer_options.lua build/gta6master-distribution/examples
Compress-Archive -Path build/gta6master-distribution/* -DestinationPath build/gta6master-x64.zip -Force
```

The ZIP contains the MIT project license and the licenses for Dear ImGui v1.92.6, MinHook v1.3.4, and Lua 5.4.8. [Project license](LICENSE)

CTest uses a standalone Win32 host to exercise loading, startup logging, menu visibility, title-bar dragging, control hit testing, unloading, reloading, and the Lua memory API. Test **Insert** and **Esc** with the actual game window focused. In-game testing confirmed that the loader found the correct runner, the DLL loaded, the log recorded 6,818 Native handlers and hook initialization, and VIctory remained responsive.

### Linux compile check (MinGW-w64 and Wine)

`tools/mingw-check.sh` cross-compiles the project on Linux with MinGW-w64 into `build-mingw/`. With `--smoke` it also runs the unit tests and loads the DLL into the test host under Wine in a fresh prefix, then checks the Lua smoke tests, that every test and example script loads, and that the DLL detaches cleanly. It needs CMake, `x86_64-w64-mingw32-gcc`, and for `--smoke` Wine and a display.

Game code is called through `fault_guard::run` and `fault_guard::guarded` ([fault guard](src/fault_guard.hpp)), which catch hardware faults and let Windows unwind the game's frames first. MSVC builds use `__try`/`__except`. GCC has no SEH keywords, so MinGW builds use a small assembly trampoline whose unwind data names `__C_specific_handler` with the scope table MSVC would emit, giving the same filtering and unwinding. `gta6master_fault_guard_test` checks both, including that a faulting frame's `__finally` cleanup runs. The Wine run is not a substitute for Windows: confirm a MinGW build on Windows before using it in the game. Destructors in the guarded code do not run on a fault with either compiler (MSVC builds use `/EHsc`), so put cleanup after the guarded call.

## Languages and credits

- **Languages:** C++ for the trainer and loader, Lua for scripts, and CMake, PowerShell, Python and shell for building and testing.
- **Claude** (Anthropic) helped write the code and documentation for this fork, including the Current Vehicle tab.
- **[oakboat/gta6master](https://github.com/oakboat/gta6master)** is the original project.
- **[Kerosene](https://kerosene.gg/research/vehicles/mod-shop-and-parts/)** provided the mod shop research, part labels and paint catalog notes ([license](LICENSE-Kerosene.txt)).
