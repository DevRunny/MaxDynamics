**MaxDynamics 1.9.1 for Max Payne 1.05 (Steam, Windows)**

### Choose which guns can disarm enemies

Pause the game and open **Options > MaxDynamics > Enemies**. Turn on **Weapon physics**, then open **Disarm weapons**. You can change any of the ten switches without restarting the game.

- Beretta, Dual Berettas, Desert Eagle and Sniper rifle are on by default, as in 1.9.0.
- Turn off all ten switches to keep weapon pickups and drops on death without letting shots disarm enemies.
- To disarm bosses, also turn on **Bosses > Disarm**.

### Shoot Dodge fix

If an explosion knocks Max down during a Shoot Dodge or as he lands, he now gets up once. The interrupted dive no longer resumes after he stands up.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.9.1/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.9.1/docs/settings.ru.md)

### Update

Close the game and replace only `d3d8.dll`. Keep your existing `MaxDynamics.ini`.

### First install

1. Close the game. Install any other fixes first.
2. Open the folder that contains `maxpayne.exe`. If dgVoodoo or DXVK provides `d3d8.dll`, rename it to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of that name somewhere safe first.
3. Copy `d3d8.dll` from **MaxDynamics-1.9.1.zip** into the game folder. MaxDynamics creates `MaxDynamics.ini` on first launch.

To report a problem, turn on **General > Logging**, reproduce the issue and attach `MaxDynamics.log` to your [report](https://github.com/DevRunny/MaxDynamics/issues).
