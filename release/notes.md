**MaxDynamics 1.11.3 for Max Payne 1.05 (Steam, Windows)**

### Graphics wrappers

MaxDynamics now works with [D3D8to9](https://github.com/crosire/d3d8to9), including version 1.13.0 from Complete FixPack 2025. Existing dgVoodoo and DXVK installations use the same backup filename as before.

### Crash reports

Turn on **General > Logging** before reproducing a crash. `MaxDynamics.log` shows which graphics wrapper loaded, the last loading stage and the remaining virtual address space. When Windows reports an unhandled exception to MaxDynamics, the log includes the error code, fault address and module offset when available.

For startup crashes, set `Enabled=1` under `[Log]` in `MaxDynamics.ini` before launching the game.

### Installation

Close the game. To update, replace only the mod's `d3d8.dll` next to `maxpayne.exe`. Keep your `MaxDynamics.ini` and any existing graphics wrapper backup.

On a first install with D3D8to9, dgVoodoo or DXVK, rename the wrapper's `d3d8.dll` to `d3d8.MaxDynamics-backup.dll` before copying the mod. Keep the wrapper's other files in place.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.11.3/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.11.3/docs/settings.ru.md)
