# MaxDynamics

[Русский](README.ru.md)

MaxDynamics adds ragdoll physics to **Max Payne 1.05 (Steam, Windows)**.
Bodies react to bullets, explosions and moving doors. MaxDynamics also speeds up
level loading, fixes the JPEG error on modern CPUs and stabilizes jumps above 60 FPS.

The game loads textures in parallel at their original resolution and reuses
animation data when you switch levels. These changes apply automatically.

[Download the latest release](https://github.com/DevRunny/MaxDynamics/releases/latest)

## Install

1. If you use D3D8to9, dgVoodoo or DXVK, rename its `d3d8.dll` to
   `d3d8.MaxDynamics-backup.dll`. Keep any existing backup safe.
2. Extract `MaxDynamics-*.zip` into the folder that contains `maxpayne.exe`.
   Install MaxDynamics after other fixes.

Keep the wrapper's other files in place. MaxDynamics loads one graphics
wrapper. Other mods that use `d3d8.dll` are incompatible. To update MaxDynamics,
replace only its `d3d8.dll`. To uninstall it, delete that file and restore
your graphics wrapper's original filename.

## In-game settings

Pause the game and open **Options > MaxDynamics**. All 55 settings are
part of the game's own menu. Changes take effect without a restart and
save automatically to `MaxDynamics.ini`.
Each slider shows its current value in parentheses on the right. The
number updates as you move the slider. Workers shows `(Auto)` in automatic mode.
Right-click a slider, a toggle icon or a toggle's name to restore that
setting's default. Locked options keep their saved values.

You can also edit `MaxDynamics.ini` next to `maxpayne.exe` while the game
is closed. The mod creates it on first launch.

To try the combat features, start with **Enemies > Hit reactions** and
**Enemies > Weapon physics**. Both are off by default.

| Page | Setting | Effect |
| --- | --- | --- |
| Enemies | Hit reactions | Enemies can brace against walls, catch a fall, cover wounds and return fire. Max can knock them down by pushing a door open. |
| Enemies | Weapon physics | Max can shoot a gun out of an enemy’s hand and catch it in midair. Disarmed enemies within 3 m charge with a pipe or bat. Farther away, they look for a gun first. |
| Enemies | Disarm weapons | Choose which guns Max can use to disarm enemies. By default, Beretta, Dual Berettas, Desert Eagle and Sniper rifle are on. Requires Weapon physics. |
| Bosses | Bullet knockdown | Bullets can knock bosses down. Requires Hit reactions. |
| Bosses | Blast knockdown | On by default when Blasts vs foes or Props vs foes is enabled. Turn it off to keep explosions from knocking bosses down. |
| Bosses | Disarm | Max can shoot weapons out of bosses’ hands. Requires Weapon physics. |
| Shoot dodge | Wall impacts | Max braces against walls and furniture during a shoot dodge. Turn on Active ragdoll here to simulate the impact through his joints. |
| Shoot dodge | Prone fire | Hold fire as Max lands to keep shooting from the ground. Release fire or press a movement key to stand up. |
| Knockdowns | Body contact | Max can knock enemies over during a jump, roll or shoot dodge. The impact deals no damage. |
| Bodies | Wounds | Show wounds, blood pools and bloody footprints. Play an extra sound on melee hits to dead bodies. |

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

## Ragdoll shadows and landing effects

With **Character Shadows** enabled, the head, torso and limbs cast soft
shadows away from the main light on the model. A contact shadow stays
under the body even in rooms with only ambient lighting. This works
with **Wounds** off. In test25 the shadows are slightly darker with a
narrower soft edge.

The first body impact triggers the game's landing effect at the point
of contact. Later cues from the same death animation are skipped. Steps,
jumps and rolls keep their usual effects.

## Wounds

In **1.12.0-test28**, use **Options > MaxDynamics > Bodies > Wounds** to show or
hide wounds on enemies and Max. The switch is on by default. Turning the switch
off clears current marks and stops the extra impact sound. Turning it
back on enables effects for new hits and lets pools form under grounded bodies.

The switch saves to `[Wounds]` in `MaxDynamics.ini` as `Enabled=1` or
`Enabled=0`. If this key is missing, wounds are on by default.

- When Max or an enemy steps in a pool or a smear, the wet shoe leaves tread marks.
  Each new print is lighter. Stepping in blood again replenishes that sole.
  The original snow prints and footstep sounds still work.
- Drops stay where they land. The pool spreads at different speeds along
  its edge and covers each drop as it reaches it.
- Floor blood draws once the last room is complete. A small mask protects
  the centre dot while the crosshair is visible.
- Pools, smears and footprints take their colour from the blood around
  wounds. A sliding body draws the pool into uneven bands that separate
  and merge, leaving fine streaks and drops along the path. Blood can
  pool again at the end of the trail.
- The renderer generates the brushes in memory. Unidentified rounds use
  the three Beretta patterns and keep their own size and range scaling.
- Bullet and pellet marks vary with the weapon and range. Blood follows
  the surface as the character moves. Fabric absorbs the blood over six
  seconds of game time. The hole itself keeps its size.
- Old trails make room for incoming rounds in long firefights. If the
  remaining marks fill the entire history, the oldest complete marks
  leave first. Closely spaced shots can overlap.
- A lead pipe or bat leaves a red scrape on exposed skin that gradually
  darkens into a bruise over eight seconds. Both stages are twice as wide
  and tall as in test12. The trickle keeps its size. A strike on a dead body also
  requests a wet impact sound, even through clothing.
- Burns follow contact on the head and body. Fire on the face covers the
  forehead, cheeks and chin. Dying from fire always leaves a head burn,
  even when the flames only reached a limb. Explosions leave soot and
  fragment cuts. Dead bodies can receive new marks.
- Max's face stays clear until death. Existing animations, mesh geometry
  and gameplay damage remain unchanged. Loading a save clears the marks.

[Settings and defaults](docs/settings.md)

## Known issues

- The mod simulates up to 24 characters at once. Large groups can lower
  the frame rate.
- Loading a save resets body poses. Respawning enemies can replace bodies.
- If a character update gets stuck in a busy loop for at least 15 seconds,
  MaxDynamics can close the game. Unsaved progress will be lost.
- Bodies can clip through furniture or pass through enemies off screen.
- Custom enemy models need a complete skeleton and the `AutoAimTarget` flag.
- When an enemy fires one of two guns, the other may still flash, make
  a sound or lose a round.

To [report a problem](https://github.com/DevRunny/MaxDynamics/issues),
turn on **General > Logging** and reproduce the problem.
Attach `MaxDynamics.log` to the issue. For startup crashes, set `Enabled=1`
under `[Log]` in `MaxDynamics.ini` before starting the game.

## Build

Use Visual Studio 2022 or newer with the x86 C++ tools, CMake and PowerShell 7.
The first build downloads libjpeg-turbo and NASM and checks their SHA-256 hashes.

| Command | Result |
| --- | --- |
| `build.cmd` | Builds `d3d8.dll` and runs the tests. |
| `build.cmd all` | Rebuilds Jolt first. |
| `.\package.ps1` | Builds, tests and writes the ZIP and checksum to `dist\`. |

`Install.cmd` installs your build and backs up the graphics wrapper.
`Delete.cmd` removes the mod and restores the wrapper.

## Licence

MaxDynamics uses the [MIT licence](LICENSE). It includes
[Jolt Physics](https://github.com/jrouwe/JoltPhysics),
[MinHook](https://github.com/TsudaKageyu/minhook) and
[libjpeg-turbo](https://github.com/libjpeg-turbo/libjpeg-turbo).
See [third-party notices](THIRD_PARTY_NOTICES.txt).

This unofficial project has no affiliation with Remedy Entertainment or Rockstar Games.
