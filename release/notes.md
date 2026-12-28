**MaxDynamics 1.9.3 for Max Payne 1.05 (Steam, Windows)**

### Moving cabs at the docks

Fixed a bug that made wounded drivers fall through the cab floor and snap back up. Both drivers now react to hits and explosions inside the moving cabs. If they lose their weapons, they stay aboard. The game still controls the trucks and triggers the scripted events when a driver dies.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.9.3/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.9.3/docs/settings.ru.md)

### Update

Close the game and replace only `d3d8.dll`. Keep your existing `MaxDynamics.ini`.

### First install

1. Close the game. Install any other fixes first.
2. Open the folder that contains `maxpayne.exe`. If dgVoodoo or DXVK provides `d3d8.dll`, rename it to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of that name somewhere safe first.
3. Copy `d3d8.dll` from **MaxDynamics-1.9.3.zip** into the game folder. MaxDynamics creates `MaxDynamics.ini` on first launch.

To report a problem, turn on **General > Logging**, reproduce the issue and attach `MaxDynamics.log` to your [report](https://github.com/DevRunny/MaxDynamics/issues).
