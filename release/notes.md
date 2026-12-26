**Advanced Physics & Combat Overhaul for Max Payne (2001)**

Requires the Steam version of Max Payne 1.05.

### Changes in 1.6.0

- Closed doors block bodies. A moving door can push a body along the floor.
- Enemies can change their step near a ledge or stair, lean on a counter or brace against a wall. They can put out an arm to break a fall and use the other arm to shield their head.
- An injured arm can sag. An enemy with a wounded knee puts more weight on the other leg. Strength returns over the next few seconds.
- Michelle stays in her scripted pose on the bed in the prologue.
- Knocking a gun loose no longer removes a live grenade or M79 round.

Enable enemy reactions for the new balance and fall behavior and for doors to push living enemies. This setting is off by default. Edit `MaxDynamics.ini` and restart the game.

```ini
[EnemyReactions]
Enabled=1
```

Enable `[WeaponPhysics]` separately if you want to shoot a gun out of an enemy's hand.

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
