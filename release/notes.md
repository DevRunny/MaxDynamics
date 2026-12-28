**Advanced Physics & Combat Overhaul for Max Payne (2001)**

Requires the Steam version of Max Payne 1.05.

### Changes in 1.7.0

Enemies can now charge Max with a lead pipe or a baseball bat after losing their gun or running out of ammo.

They first try to draw a spare or pick up a loaded gun within 8 metres in the same room. If neither is available, they use the pipe or bat they already have. Enemies without one get either weapon at random.

Enemies still reload if they have ammo left. Those with unlimited ammo keep it.

To enable this feature, edit `MaxDynamics.ini` and restart the game. Weapon physics is off by default.

```ini
[WeaponPhysics]
Enabled=1
```

Shoot an enemy’s gun with a Beretta, Desert Eagle or sniper rifle to knock it loose. Shots to the arm can also disarm enemies if you enable `[EnemyReactions]`. Bosses keep their weapons.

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
