**MaxDynamics 1.10.1 for Max Payne 1.05 (Steam, Windows)**

### Fixes

- Opening a door pushes bodies on the ground. With **Enemies > Hit reactions** on, it also pushes a standing enemy, even if the door swings back on contact.
- Fixed enemies falling through moving platforms, lifts and the crane at the docks.
- Fixed a freeze that could happen when an enemy rolled or got back up after a fall.

If a character update gets stuck in a busy loop for at least 15 seconds, MaxDynamics can close the game. Unsaved progress will be lost.

### Installation

Close the game. To update, replace only `d3d8.dll` next to `maxpayne.exe` with the one from **MaxDynamics-1.10.1.zip**. Keep your `MaxDynamics.ini` and any existing graphics wrapper backup.

On a first install with dgVoodoo or DXVK, rename the wrapper's `d3d8.dll` to `d3d8.MaxDynamics-backup.dll` before copying the mod.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.10.1/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.10.1/docs/settings.ru.md)
