Windows x64 build of this fork of [oakboat/gta6master](https://github.com/oakboat/gta6master), built from this tag.

**What's new**
- **Current Vehicle tab:** sit in a vehicle, click **Read Current Vehicle**, open a category, pick a part and click **Fit Part**. Pick **None** and click **Remove Part** to empty a slot. A green message means it took, yellow means it did not.
- **Paint Color:** pick any primary or secondary color and click **Apply Color**. The closest of the game's own paints is fitted.
- **Arrange the categories:** drag a category onto another to move it there. The order is saved, and **Reset Order** puts it back.
- **Sorting:** the arrow button switches the lists between ascending and descending. **Hide unavailable** leaves out what the vehicle has no parts for. Both are saved.
- **Window position:** the menu opens where you last dragged it. **Settings > Reset Window Position** centers it again.
- **Esc** closes the menu, and the menu keeps that key press from the game so it should not pause.

Tested in game on Scarlett 1.0.2.1: applying a primary color. Other parts depend on the vehicle, and not every slot has been tried.

The vehicle pictures, photo run and automatic injection from v1.0 are still included. The README has full instructions and screenshots.

**How to use:** unzip, start the game, then run `gta6master.exe`. It injects into vodka.exe by itself after about 8 seconds. Press Insert or Home in the game to open the menu.

See **Known issues** in the README for the vodka F7 first-person bug.

**Linux:** there is no separate Linux build, from the original project or from this fork. The trainer injects a Windows DLL into the Windows game process. On Linux, run this same zip inside the same Wine or Proton prefix as the game. This works the same way as the original project, but it is untested here.
