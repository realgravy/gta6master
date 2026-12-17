Windows x64 build of this fork of [oakboat/gta6master](https://github.com/oakboat/gta6master), built from this tag.

**What's new**
- The vehicle tab shows a picture of the selected vehicle beside the vehicle list. Vehicles without a picture are greyed out, and double-clicking a vehicle spawns it.
- **Automatic photo run:** spawns each vehicle at the distance and angle you choose, places it on the ground, hides your character, takes the picture and removes the vehicle. A progress overlay shows how many are left, and Esc stops the run.
- You can Ctrl/Shift-select vehicles to photograph only those, delete pictures (they go to the Recycle Bin), or add your own pictures in `%LOCALAPPDATA%\gta6master\vehicle_pictures`.
- Default keys: Insert or Home opens the menu, and End teleports to the waypoint.
- The loader injects into `vodka.exe` automatically and refuses Explorer, launchers and settings windows. Its title shows the build version.

**How to use:** unzip, start the game, then run `gta6master.exe`. It injects into vodka.exe by itself after about 8 seconds. Press Insert or Home in the game to open the menu.

See **Known issues** in the README for the vodka F7 first-person bug.

**Linux:** there is no separate Linux build, from the original project or from this fork. The trainer injects a Windows DLL into the Windows game process. On Linux, run this same zip inside the same Wine or Proton prefix as the game. This works the same way as the original project, but it is untested here.
