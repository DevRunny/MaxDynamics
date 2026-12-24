# MaxRagdolls

**Ragdoll physics for Max Payne (2001).** The dead fall where they are hit, lie
where they land, and react to what happens to them afterwards. One file, no
installer.

[![Build](../../actions/workflows/release.yml/badge.svg)](../../actions/workflows/release.yml)
![Max Payne 1.05 (Steam)](https://img.shields.io/badge/Max%20Payne-1.05%20Steam-b22222)
![Windows](https://img.shields.io/badge/platform-Windows-0078d6)
[![Licence: MIT](https://img.shields.io/badge/licence-MIT-green)](LICENSE)

### [Download the latest release](../../releases/latest)

## Features

### Bodies

- The dead fall under physics instead of playing a fixed death animation, and
  stay where they fell, keeping their shape and bending at the joints.
- Where the game brings the same enemies back again and again, a body lies until
  the game needs that enemy for a new fight.
- Nobody is stopped by a corpse: the player and his enemies walk through the
  dead and brush them aside with their legs.
- A flying body does not pass through the living: it hits them and bounces off.
- A man dies once: shooting or beating his corpse does not make him scream
  again.
- Backpacks and pouches stay on their bodies.

### Weapons and explosions

- A bullet pushes the part of the body it hits, and the joints drag the rest
  along. Heavy weapons throw bodies further, bursts add up.
- Corpses can still be shot: they jerk when the bullet reaches them.
- An explosion blows the men it kills off their feet and tosses the bodies
  already on the ground high into the air, arms and legs flailing. Walls give
  cover.
- A man who burns to death plays the game's burning animation first, then drops.

### The player

- Max falls the same way when he dies, and flies on if he dies in a dive.
- The death camera follows his body smoothly.

### Feel

- Bodies slow down with bullet time.
- No frame rate limit of its own, and bodies behave the same at any frame rate.
- How hard each weapon throws, how heavy bodies are and how fast they fall can
  all be changed in a plain text file.

## Installation

You need **Max Payne 1.05, the Steam version**, on Windows. Nothing else: no
other fix or mod is required, not even on a clean installation.

> [!IMPORTANT]
> **Install it either on a vanilla game with no fixes, or only after all your
> fixes are installed.** MaxRagdolls goes in last. A fix added later may replace
> its `d3d8.dll`; if that happens, rename the new `d3d8.dll` to
> `d3d8.MaxRagdolls-backup.dll` and extract the archive again.

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`. In Steam: right-click
   *Max Payne*, then *Manage*, then *Browse local files*.
3. Download `MaxRagdolls-x.y.z.zip` from the
   [latest release](../../releases/latest) and extract it into that folder.
4. Play.

> [!IMPORTANT]
> **Is there a `d3d8.dll` in the game folder already?** Rename it to
> `d3d8.MaxRagdolls-backup.dll` **before** you extract the archive. It is usually
> a graphics wrapper (dgVoodoo or DXVK): MaxRagdolls keeps the game drawing
> through it, with its settings. Any other mod that comes as `d3d8.dll` cannot be
> used together with this one.

**The JPEG fix is built in.** On current processors the unmodified game stops
while loading a level with `Failed to decode JPG image`, because of an old
processor check in its `rlmfc.dll`. MaxRagdolls corrects it in memory when the
game starts; no game file is changed. The correction lasts as long as the mod
is installed.

**Updating:** replace `d3d8.dll` with the new one. Your settings stay. If the
`d3d8.dll` in the folder is already MaxRagdolls, just overwrite it.

**Uninstalling:** delete `d3d8.dll`. If there is a
`d3d8.MaxRagdolls-backup.dll`, rename it back to `d3d8.dll`.
`MaxRagdolls.ini` and `MaxRagdolls.log` can be deleted too.

## Settings

`MaxRagdolls.ini` appears next to `maxpayne.exe` the first time you play, with
every setting explained inside. Changes take effect when the game is restarted.
Delete the file to get the defaults back.

| Section | Key | Default | Range | What it does |
| --- | --- | --- | --- | --- |
| `[Impulse]` | `All` | `2.5` | 0 to 5 | How hard all weapons throw bodies. |
| `[Impulse]` | one key per weapon | `1.0` | 0 to 5 | Multiplied by `All`; the result is capped at 5. 0 is no push. |
| `[Body]` | `Weight` | `1.0` | 0.2 to 5 | Heavier bodies are moved less by bullets, explosions and the player. |
| `[Body]` | `Gravity` | `1.0` | 0.2 to 3 | Above 1 bodies drop faster and fly lower, below 1 they float. |
| `[Explosion]` | `AnimationTime` | `0.2` | 0 to 3 s | How long the game's blown-away animation plays before the ragdoll takes over. |
| `[Molotov]` | `AnimationTime` | `2.5` | 0 to 6 s | The same for the burning animation. A bullet or a grenade ends it sooner. |
| `[Display]` | `MaxFPS` | `0` | 0, or 20 to 1000 | Frame rate limit of the mod, 0 is none. |
| `[Log]` | `Enabled` | `0` | 0 or 1 | Writes `MaxRagdolls.log` to the game folder. |

The weapon keys are `LeadPipe`, `BaseballBat`, `Beretta`, `DualBeretta`,
`DesertEagle`, `SawedOff`, `PumpShotgun`, `Ingram`, `DualIngram`,
`ColtCommando`, `Jackhammer`, `Molotov`, `Grenade`, `M79` and `Sniper`.

## Troubleshooting

- **No `MaxRagdolls.ini` after starting the game:** `d3d8.dll` is not being
  loaded. Check that it lies next to `maxpayne.exe`.
- **`Failed to decode JPG image` when a level loads:** the fix is not working.
  Check for `MaxRagdolls.ini` as above. If it is there, turn the log on and
  report what the line starting with `jpeg:` says.
- **Something looks wrong:** set `Enabled=1` under `[Log]`, play until it
  happens again, then
  [open an issue](../../issues) with `MaxRagdolls.log` and a description.

## Known limitations

- Only the Steam version 1.05 is supported.
- At most 24 bodies are kept; the oldest are removed first. Loading a save or
  changing the level removes them all.
- Many bodies moving at once can lower the frame rate.
- Loose clothing has no physics of its own.
- A body may now and then rest partly inside a piece of furniture.
- A man hit by a flying body is not moved or hurt. One who is out of view is not
  felt, and a low flying body can pass between his legs.

## How it works

`d3d8.dll` is loaded by the game's Direct3D 8 renderer and passes all drawing on
to the system or to your graphics wrapper. Inside `maxpayne.exe` it hooks a few
functions of the game, each only after finding the bytes it expects there,
builds a jointed body for every man who dies, simulates it against the level's
own geometry with [Jolt Physics](https://github.com/jrouwe/JoltPhysics), and
hands the pose back to the game to draw.

## Building from source

You need Visual Studio 2022 or newer, or its Build Tools, with the C++ x86
compiler.

```bat
build.cmd        :: builds d3d8.dll and runs the tests
build.cmd all    :: also rebuilds the physics library
```

```powershell
# build, test and pack the release archive into dist\
powershell -ExecutionPolicy Bypass -File package.ps1
```

`Install.cmd` installs the `d3d8.dll` you have built and keeps a graphics
wrapper for you; `Delete.cmd` removes it and puts the wrapper back. Neither
changes the game's own files.

To publish a release, set the version in `src/version.h`, commit, and push a tag
of the same number:

```bat
git tag v1.0.0
git push origin v1.0.0
```

GitHub builds the archive and attaches it to the release.

## Licence and credits

MaxRagdolls is released under the [MIT licence](LICENSE). It is built with
[Jolt Physics](https://github.com/jrouwe/JoltPhysics) (MIT) and
[MinHook](https://github.com/TsudaKageyu/minhook) (BSD 2-Clause); see
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).

This is an unofficial fan project, not affiliated with or endorsed by Remedy
Entertainment or Rockstar Games. Max Payne is a trademark of its owners. No game
files are included.
