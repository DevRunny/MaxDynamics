Ragdoll physics for Max Payne (2001), Steam version 1.05.

**JPEG fix** prevents `Failed to decode JPG image` on modern CPUs. Always on.

### New in 1.2.0

**High FPS jump fix** stabilizes jumps and shoot dodges above 60 FPS without a frame cap. Enabled by default (`HighFPSFix=1`).

- Adjust jump heights independently at any FPS. Defaults are `JumpHeight=1.0` and `ShootDodgeHeight=2.0`. Set both to `1.0` for original heights.
- Max can brace and rebound off walls and furniture while firing. Active Ragdoll uses Jolt Physics to move his joints on impact.
- Max can knock down several enemies in a roll, jump or shoot dodge, or when a blast throws him into them. A direct grenade hit can knock an enemy down before detonation.
- Grenades, M79 rounds and exploding objects can knock down survivors. The camera follows Max through landing and recovery. Falls over 5 m can deal extra damage.
- Characters get up according to their landing pose. Backpacks stay attached. Enemies killed mid-rise fall from their current pose.
- Shots into bodies on the ground move the part hit and can produce blood effects. Fatal shots retain their original force.

The eight options under `[ShootDodge]` and `[Knockdown]` default to off. See `MaxRagdolls.txt` for examples.

### Update

Close the game and replace only the mod's `d3d8.dll`. Keep your `MaxRagdolls.ini` and any `d3d8.MaxRagdolls-backup.dll`. Missing settings use the defaults. The old `MaxFPS` setting is ignored.

### Install

**Install it either on a vanilla game with no fixes, or only after all your fixes are installed.**

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. **Is there a `d3d8.dll` already** (dgVoodoo, DXVK)? Rename it to `d3d8.MaxRagdolls-backup.dll`. Do not overwrite it.
4. Download `MaxRagdolls-*.zip` below and extract it into the game folder.

Details, settings and uninstallation are in `MaxRagdolls.txt` inside the archive.

The `.sha256` file holds the checksum of the archive.
