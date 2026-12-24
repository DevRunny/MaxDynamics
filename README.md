# MaxRagdolls

Ragdoll physics for Max Payne (2001).

[![Build](../../actions/workflows/release.yml/badge.svg)](../../actions/workflows/release.yml)
![Max Payne 1.05 (Steam)](https://img.shields.io/badge/Max%20Payne-1.05%20Steam-b22222)
![Windows](https://img.shields.io/badge/platform-Windows-0078d6)
[![Licence: MIT](https://img.shields.io/badge/licence-MIT-green)](LICENSE)

### [Download the latest release](../../releases/latest)

## Features

- Dead bodies fall under physics and stay where they land.
- Bullets push the part of the body they hit. Heavier weapons push harder.
- Explosions throw bodies into the air, including those already on the ground.
  Walls block the blast.
- Burning enemies play the original animation before they fall.
- Max also becomes a ragdoll when he dies, and the death camera follows him.
- The player and enemies can walk through bodies and push them with their legs.
- A body that flies into a living enemy bounces off him.
- Corpses no longer scream when shot or hit.
- Where enemies respawn, a body stays until the game needs that enemy again.
- Weapon force, body weight and gravity are configurable.

## Installation

You need the Steam version of Max Payne (1.05).

> [!IMPORTANT]
> Install the mod on a game without fixes, or after all your fixes are
> installed. No other fixes are required.

1. If the game folder already has a `d3d8.dll` (from dgVoodoo or DXVK, for
   example), rename it to `d3d8.MaxRagdolls-backup.dll`. MaxRagdolls will keep
   using it.
2. Extract the zip from the [latest release](../../releases/latest) into the
   folder with `maxpayne.exe`.

If a fix installed later replaces `d3d8.dll`, repeat these steps. Other mods
that come as `d3d8.dll`, apart from graphics wrappers, are not compatible.

To update, overwrite `d3d8.dll`. Do not rename the old one.

To uninstall, delete `d3d8.dll` and rename the backup back, if you have one.

The mod also fixes the `Failed to decode JPG image` error that the game shows on
current processors. The fix is applied in memory, so it works only while the mod
is installed. No game files are changed.

## Settings

`MaxRagdolls.ini` is created next to `maxpayne.exe` on the first launch. Restart
the game after editing it.

| Section | Key | Default | Range | Description |
| --- | --- | --- | --- | --- |
| `[Impulse]` | `All` | `2.5` | 0 to 5 | Force of all weapons. |
| `[Impulse]` | weapon name | `1.0` | 0 to 5 | Force of one weapon. Multiplied by `All`, up to 5. |
| `[Body]` | `Weight` | `1.0` | 0.2 to 5 | Heavier bodies are harder to move. |
| `[Body]` | `Gravity` | `1.0` | 0.2 to 3 | Higher values make bodies fall faster. |
| `[Explosion]` | `AnimationTime` | `0.2` | 0 to 3 s | Length of the explosion animation before the ragdoll starts. |
| `[Molotov]` | `AnimationTime` | `2.5` | 0 to 6 s | Length of the burning animation. A bullet or grenade ends it early. |
| `[Display]` | `MaxFPS` | `0` | 0, or 20 to 1000 | Frame rate limit. 0 means no limit. |
| `[Log]` | `Enabled` | `0` | 0 or 1 | Writes `MaxRagdolls.log`. |

Weapon names: `LeadPipe`, `BaseballBat`, `Beretta`, `DualBeretta`,
`DesertEagle`, `SawedOff`, `PumpShotgun`, `Ingram`, `DualIngram`,
`ColtCommando`, `Jackhammer`, `Molotov`, `Grenade`, `M79`, `Sniper`.

## Troubleshooting

If `MaxRagdolls.ini` does not appear, the game is not loading `d3d8.dll`. Check
that the file is next to `maxpayne.exe`.

For other problems, set `Enabled=1` under `[Log]`, reproduce the problem and
[open an issue](../../issues) with `MaxRagdolls.log` attached.

## Known limitations

- Up to 24 bodies are kept, and the oldest are removed first. Loading a save or
  changing the level removes all of them.
- Many moving bodies can lower the frame rate.
- Loose clothing is not simulated.
- Bodies sometimes end up partly inside furniture.
- Enemies hit by a flying body are not moved or hurt.
- A flying body can pass through an enemy who is off screen, or between an
  enemy's legs.

## How it works

The game's renderer loads `d3d8.dll`, which passes drawing on to Direct3D or to
your graphics wrapper. The mod hooks several game functions after checking that
their code is what it expects. It builds a ragdoll for each dead character,
simulates it against the level geometry with
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) and sends the pose back to
the game.

## Building from source

Requires Visual Studio 2022 or newer (or Build Tools) with the C++ x86 compiler.

```bat
build.cmd        :: build d3d8.dll and run the tests
build.cmd all    :: also rebuild the physics library
```

```powershell
# build, test and pack the release zip into dist\
powershell -ExecutionPolicy Bypass -File package.ps1
```

`Install.cmd` installs your build and backs up a graphics wrapper. `Delete.cmd`
removes the build and restores the wrapper.

To publish a release, set the version in `src/version.h`, commit and push a
matching tag. GitHub builds the zip and attaches it to the release.

```bat
git tag v1.0.0
git push origin v1.0.0
```

## Licence and credits

MaxRagdolls uses the [MIT licence](LICENSE). It is built with
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) (MIT) and
[MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause). See
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

This is an unofficial fan project, not affiliated with Remedy Entertainment or
Rockstar Games.
