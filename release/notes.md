**Advanced Physics & Combat Overhaul for Max Payne (2001)**

Requires the Steam version of Max Payne 1.05.

### Changes in 1.6.1

- Enemies who fall off a ledge get up where they land if there’s room to stand. The get-up animation used to pull them back up to the ledge.
- Bosses flinch briefly when shot. Bullets can’t knock them down or interrupt their recovery after a blast.
- Wounded enemies can keep firing as their knees give way if they still have a grip on the gun and can aim.
- Only the Beretta (single or dual), Desert Eagle and sniper rifle can disarm enemies. Bosses can’t be disarmed.

To enable physical hit reactions, edit `MaxDynamics.ini` and restart the game. This setting is off by default.

```ini
[EnemyReactions]
Enabled=1
```

To disarm enemies, set `Enabled=1` under `[WeaponPhysics]` and shoot their gun. With both settings on, hits to the arm can also knock the gun loose.

Explosions can still knock bosses down if you enable `GrenadeBlastEnemies` or `ObjectBlastEnemies` under `[Knockdown]`.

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
