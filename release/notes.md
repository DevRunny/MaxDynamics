**MaxDynamics 1.9.0 for Max Payne 1.05 (Steam, Windows)**

Pause the game and open **Options > MaxDynamics**. All 44 settings are now built into the game's own menu. Changes take effect without a restart and save automatically to `MaxDynamics.ini`.

### What's new

- **Enemies** and **Shoot dodge** show which options work together. For example, turn on **Wall impacts** to unlock **Active ragdoll**. **Prone fire** works on its own.
- **Bosses** has separate switches for bullet knockdowns, blast knockdowns and disarming. By default, bullets cannot knock bosses down or disarm them. Bosses follow the blast settings for enemies.
- **Knockdowns** lets you turn off all six options at once. Max can now knock an enemy down and bounce off a wall in the same dive.
- **Impulse** controls hit force for all weapons or for each of the 15 weapons separately. Open **More weapons** for the rest of the list.
- **Bodies** controls weight, gravity and death animation timing. **General** includes jump height, the high FPS fix, physics threads and logging.

When a required option is off, dependent switches show **Off**. Turn it back on to restore your saved choices. Turning off **Impulse** or **Knockdowns** also keeps your individual settings.

The menu is in English. You can still edit `MaxDynamics.ini` while the game is closed. Manual edits take effect on the next launch.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.9.0/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.9.0/docs/settings.ru.md)

### Update

Close the game and replace only `d3d8.dll`. Keep your existing `MaxDynamics.ini`.

### First install

1. Close the game. Install any other fixes first.
2. Open the folder that contains `maxpayne.exe`. If dgVoodoo or DXVK provides `d3d8.dll`, rename it to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of that name somewhere safe first.
3. Copy `d3d8.dll` from **MaxDynamics-1.9.0.zip** into the game folder. MaxDynamics creates `MaxDynamics.ini` on first launch.

To report a problem, turn on **General > Logging**, reproduce the issue and attach `MaxDynamics.log` to your [report](https://github.com/DevRunny/MaxDynamics/issues).
