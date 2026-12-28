**Advanced Physics & Combat Overhaul for Max Payne (2001)**

Requires the Steam version of Max Payne 1.05.

### Changes in 1.8.0

**Near misses and fatal hits**

- Enemies duck or turn away when a bullet passes close to their head or shoulders or hits a surface near their face. They stay low under sustained fire. Bosses flinch only at the start of a burst. Accuracy and rate of fire stay the same.
- After a fatal hit to the torso or pelvis, an enemy can finish a step or brace against a wall as his knees give way. A fatal headshot or heavy impact makes him go limp immediately.
- A dying enemy can hold on to his gun briefly. An injured arm lets go sooner. Paired guns can drop separately. The right hand controls when a two-handed weapon drops. Max can pick up a gun while it's still in the enemy's hand.

**Disarming enemies and fighting at close range**

- Disarm an enemy within 3 metres of Max and he draws a pipe or bat. If he still has a second pistol, he keeps shooting.
- Farther away, an enemy can draw a spare, catch his gun on the rebound or look for a loaded gun within 8 metres in the same room. He can roll towards it if the path is clear. If Max closes to 3 metres during the search, the enemy switches to melee.
- Enemies with a pipe or bat can pick up a gun along the way. They keep fighting up close and switch to the gun when Max is at least 6 metres away.
- Enemies swing only when Max is within reach and no ally is in the way.

### Settings

To try all the changes, set `Enabled=1` in both sections of `MaxDynamics.ini` and restart the game. Both sections are off by default.

```ini
[EnemyReactions]
Enabled=1
NearMissReactions=1
FatalReactions=1

[WeaponPhysics]
Enabled=1
HoldWeaponOnDeath=1
```

The three new settings default to `1` even if your INI doesn't list them. Set any of them to `0` to turn that feature off. `HoldWeaponOnDeath` requires both sections to be enabled.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.8.0/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.8.0/docs/settings.ru.md)

### Install

To update, replace only `d3d8.dll`. Keep your existing `MaxDynamics.ini`.

Install MaxDynamics last if you use other fixes. None are required.

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. If you have a graphics wrapper such as dgVoodoo or DXVK, rename its `d3d8.dll` to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of the same name somewhere safe first.
4. Download `MaxDynamics-*.zip` below and extract it into the game folder.

On first launch, MaxDynamics creates `MaxDynamics.ini` next to `maxpayne.exe`. Restart the game after editing your settings.

For support, set `Enabled=1` under `[Log]` in `MaxDynamics.ini`, restart, reproduce the problem and attach `MaxDynamics.log` to your report.

The archive includes settings and uninstall instructions in `MaxDynamics.txt` and licences in `MaxDynamics-licenses.txt`. The separate `.sha256` file holds the archive checksum.
