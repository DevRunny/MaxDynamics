**MaxDynamics 1.9.2 for Max Payne 1.05 (Steam, Windows)**

### Weapon pickup fix

Fixed a freeze that could happen when Max picked up a disarmed enemy’s gun while the enemy was getting back up. The enemy now finishes reacting to the hit before reaching for a lead pipe or baseball bat.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.9.2/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.9.2/docs/settings.ru.md)

### Update

Close the game and replace only `d3d8.dll`. Keep your existing `MaxDynamics.ini`.

### First install

1. Close the game. Install any other fixes first.
2. Open the folder that contains `maxpayne.exe`. If dgVoodoo or DXVK provides `d3d8.dll`, rename it to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of that name somewhere safe first.
3. Copy `d3d8.dll` from **MaxDynamics-1.9.2.zip** into the game folder. MaxDynamics creates `MaxDynamics.ini` on first launch.

To report a problem, turn on **General > Logging**, reproduce the issue and attach `MaxDynamics.log` to your [report](https://github.com/DevRunny/MaxDynamics/issues).
