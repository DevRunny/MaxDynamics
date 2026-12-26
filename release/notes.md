Ragdoll and weapon physics for Max Payne (2001), Steam version 1.05.

### Weapon physics in 1.3.0

Shoot a gun out of an enemy's hand, catch it in midair or send it sliding across the floor with another shot.

**Off by default.** To enable weapon physics, edit or add this section in `MaxRagdolls.ini` and restart the game.

```ini
[WeaponPhysics]
Enabled=1
```

- A shot that hits only the gun deals no damage. With paired Berettas or Ingrams, only the gun you hit drops.
- Enemies draw a spare or turn and run for a weapon. Even wounded enemies can recover their own gun or pick up a loaded one dropped nearby.
- Guns keep the rounds left in their magazines. Guns dropped on death also react to bullets. Weapons placed by level designers keep their original behaviour.

### Built-in fixes

- **JPEG fix** prevents `Failed to decode JPG image` on modern CPUs. Always on.
- **High FPS jump fix** stabilizes jumps and shoot dodges above 60 FPS without a frame cap. Enabled by default.

### Update

Close the game and replace only the mod's `d3d8.dll`. Keep your `MaxRagdolls.ini` and any `d3d8.MaxRagdolls-backup.dll`. Existing settings take priority. If the INI has no `[WeaponPhysics]` section, weapon physics stays off.

### Install

**Install it either on a vanilla game with no fixes, or only after all your fixes are installed.**

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. **Is there a `d3d8.dll` already** (dgVoodoo, DXVK)? Rename it to `d3d8.MaxRagdolls-backup.dll`. Do not overwrite it.
4. Download `MaxRagdolls-*.zip` below and extract it into the game folder.

Details, settings and uninstallation are in `MaxRagdolls.txt` inside the archive.

The `.sha256` file holds the checksum of the archive.
