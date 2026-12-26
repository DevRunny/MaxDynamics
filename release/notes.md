## MaxDynamics (formerly MaxRagdolls)

**Settings file changed.** MaxDynamics reads only `MaxDynamics.ini`. It ignores `MaxRagdolls.ini` and does not migrate settings. To keep your settings, rename `MaxRagdolls.ini` to `MaxDynamics.ini` before the first launch. If the new file already exists, copy the values you want into it by hand. If `MaxDynamics.ini` is missing at launch, the mod creates it with the defaults.

**Advanced Physics & Combat Overhaul for Max Payne (2001)**

Requires the Steam version of Max Payne 1.05.

### Enemy bullet reactions

Wounded enemies can step back, bend a knee, cover the most serious wound to the torso or pelvis and return fire if they can still aim. Enemies who lose their footing can fall and get back up. The game skips the queued pain animation after a physical reaction.

Head shots distribute the impact across the body and limit recoil at the head. Hits to a leg let the knee bend as the other leg takes the weight.

**Experimental and off by default.** To try it, edit or add this section in `MaxDynamics.ini` and restart the game.

```ini
[EnemyReactions]
Enabled=1
```

Enable `[WeaponPhysics]` separately if you want to shoot a gun out of an enemy's hand.

### Performance

Characters can reuse identical collision meshes. Large groups of moving bodies can use up to two Jolt worker threads. In seven paired tests at 60 FPS with 14 bodies and 14 distinct meshes, the median time to prepare the first frame fell from 25.34 to 15.73 ms. These tests use synthetic level geometry and exclude the game's rendering and AI. Results vary by machine and scene.

### Prone fire

Hold fire as Max lands after a shoot dodge to keep shooting from the ground. You can aim in any direction. Slow motion ends at the usual time.

**Off by default.** Edit or add these lines in `MaxDynamics.ini` and restart the game. Prone fire works independently of collisions and weapon physics.

```ini
[ShootDodge]
ProneFire=1
```

- Max gets up when you release fire or empty the magazine. With paired Berettas or Ingrams, he can finish both magazines.
- Press a movement key to get up early. Holding the direction of the dive won't interrupt firing.
- Reload or select another weapon and Max gets up first, then carries out the command.

### Built-in fixes

- **JPEG fix** prevents `Failed to decode JPG image` on modern CPUs. Always on.
- **High FPS jump fix** stabilizes jumps and shoot dodges above 60 FPS without a frame cap. Enabled by default.

### Update

Close the game and replace only the mod's `d3d8.dll`. Keep your `MaxDynamics.ini` and graphics wrapper backups. If you are switching from MaxRagdolls, follow the settings instructions above before starting the game.

### Install

Install MaxDynamics last if you use other fixes. None are required.

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. If you have a graphics wrapper such as dgVoodoo or DXVK, rename its `d3d8.dll` to `d3d8.MaxDynamics-backup.dll`. Move any existing backup of the same name somewhere safe first.
4. Download `MaxDynamics-*.zip` below and extract it into the game folder.

MaxDynamics looks for `d3d8.MaxDynamics-backup.dll` first and uses `d3d8.MaxRagdolls-backup.dll` if the new backup is absent.

For support, set `Enabled=1` under `[Log]` in `MaxDynamics.ini`, restart, reproduce the problem and attach `MaxDynamics.log` to your report.

The archive includes settings and uninstall instructions in `MaxDynamics.txt` and licences in `MaxDynamics-licenses.txt`. The separate `.sha256` file holds the archive checksum.
