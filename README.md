# MaxDynamics

[Русский](README.ru.md)

MaxDynamics adds ragdoll physics to **Max Payne 1.05 (Steam, Windows)**.
Bodies react to bullets, explosions and moving doors. The mod also fixes the JPEG loading
error on modern CPUs and stabilizes jumps above 60 FPS.

[Download the latest release](https://github.com/DevRunny/MaxDynamics/releases/latest)

## Install

1. If you use dgVoodoo or DXVK, rename its `d3d8.dll` to
   `d3d8.MaxDynamics-backup.dll`. Keep any existing backup safe.
2. Extract `MaxDynamics-*.zip` into the folder that contains `maxpayne.exe`.
   Install MaxDynamics after other fixes.

Other mods that use `d3d8.dll` are incompatible. To update MaxDynamics,
replace only its `d3d8.dll`. To uninstall it, delete that file and restore
your graphics wrapper's original filename.

## Optional Widescreen Fix

MaxDynamics includes physics, combat, the high FPS fix and the JPEG fix.
If you already use another widescreen fix, install only `MaxDynamics-*.zip`.

The separate `WidescreenFix-*.zip` widens the view, moves health and ammo to
the edges and fills a 16:9 screen with the menu and chapter loading screens.
Comics keep their original proportions and controls.

| Setup | Files next to `maxpayne.exe` |
| --- | --- |
| MaxDynamics only | `d3d8.dll` from MaxDynamics |
| Both | `d3d8.dll` from MaxDynamics and `WidescreenFix.dll` from the same release |
| Widescreen Fix only | Rename `WidescreenFix.dll` to `d3d8.dll`. Back up any existing DLL first. |

Select a widescreen resolution in the launcher. Use one widescreen fix at
a time. To switch off the optional fix, close the game and remove its DLL.

## In-game settings

Pause the game and open **Options > MaxDynamics**. All 54 settings are
part of the game's own menu. Changes take effect without a restart and
save automatically to `MaxDynamics.ini`.

You can also edit `MaxDynamics.ini` next to `maxpayne.exe` while the game
is closed. The mod creates it on first launch.

To try the combat features, start with **Enemies > Hit reactions** and
**Enemies > Weapon physics**. Both are off by default.

| Page | Setting | Effect |
| --- | --- | --- |
| Enemies | Hit reactions | Enemies can brace against walls, catch a fall, cover wounds and return fire. Opening a door can push them back. |
| Enemies | Weapon physics | Max can shoot a gun out of an enemy’s hand and catch it in midair. Disarmed enemies within 3 m charge with a pipe or bat. Farther away, they look for a gun first. |
| Enemies | Disarm weapons | Choose which guns Max can use to disarm enemies. By default, Beretta, Dual Berettas, Desert Eagle and Sniper rifle are on. Requires Weapon physics. |
| Bosses | Bullet knockdown | Bullets can knock bosses down. Requires Hit reactions. |
| Bosses | Blast knockdown | On by default when Blasts vs foes or Props vs foes is enabled. Turn it off to keep explosions from knocking bosses down. |
| Bosses | Disarm | Max can shoot weapons out of bosses’ hands. Requires Weapon physics. |
| Shoot dodge | Wall impacts | Max braces against walls and furniture during a shoot dodge. Turn on Active ragdoll here to simulate the impact through his joints. |
| Shoot dodge | Prone fire | Hold fire as Max lands to keep shooting from the ground. Release fire or press a movement key to stand up. |
| Knockdowns | Body contact | Max can knock enemies over during a jump, roll or shoot dodge. The impact deals no damage. |

**Wall impacts** and **Body contact** work together. Max can knock an enemy
down and rebound off a wall in the same dive. Turning off **Knockdowns**
disables all six switches on that page. Dependent switches show **Off** and
stay locked until you turn the required options back on. Their settings return automatically.

Open **Impulse** to toggle hit force or adjust **All weapons**. The weapon
list continues under **More weapons**. Turning **Impulse** off keeps the multipliers.

With enemy reactions on, enemies duck when bullets pass close by.
After a fatal hit they can finish a step or brace against a wall.
Enable weapon physics too and Max can pick up a gun while the falling
enemy still holds it.

[All settings](docs/settings.md) · [Все настройки](docs/settings.ru.md)

## Known issues

- The mod simulates up to 24 characters at once. Large groups can lower
  the frame rate.
- Loading a save resets body poses. Respawning enemies can replace bodies.
- Bodies can clip through furniture or pass through enemies off screen.
- Custom enemy models need a complete skeleton and the `AutoAimTarget` flag.
- When an enemy fires one of two guns, the other may still flash, make
  a sound or lose a round.

To [report a problem](https://github.com/DevRunny/MaxDynamics/issues),
turn on **General > Logging** and reproduce the problem.
Attach `MaxDynamics.log` to the issue.

## Build

Use Visual Studio 2022 or newer with the x86 C++ tools.

| Command | Result |
| --- | --- |
| `build.cmd` | Builds both DLLs and runs the tests. |
| `build.cmd all` | Rebuilds Jolt first. |
| `.\package.ps1` | Builds and tests both DLLs. Writes two ZIP files and their checksums to `dist\`. |

`Install.cmd` installs your build and backs up the graphics wrapper.
`Delete.cmd` removes the mod and restores the wrapper.

## Licence

MaxDynamics uses the [MIT licence](LICENSE). It includes
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) and
[MinHook](https://github.com/TsudaKageyu/minhook).
See [third-party notices](THIRD_PARTY_NOTICES.txt).

This unofficial project has no affiliation with Remedy Entertainment or Rockstar Games.
