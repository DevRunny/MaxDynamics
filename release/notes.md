Ragdoll and weapon physics for Max Payne (2001), Steam version 1.05.

### Prone fire in 1.4.0

Hold fire as Max lands after a shoot dodge to keep shooting from the ground. You can aim in any direction. Slow motion ends at the usual time.

**Off by default.** Edit or add these lines in `MaxRagdolls.ini` and restart the game. Prone fire works independently of collisions and weapon physics.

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

Close the game and replace only the mod's `d3d8.dll`. Keep your `MaxRagdolls.ini` and any `d3d8.MaxRagdolls-backup.dll`.

### Install

**Install it either on a vanilla game with no fixes, or only after all your fixes are installed.**

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. **Is there a `d3d8.dll` already** (dgVoodoo, DXVK)? Rename it to `d3d8.MaxRagdolls-backup.dll`. Do not overwrite it.
4. Download `MaxRagdolls-*.zip` below and extract it into the game folder.

Details, settings and uninstallation are in `MaxRagdolls.txt` inside the archive.

The `.sha256` file holds the checksum of the archive.
