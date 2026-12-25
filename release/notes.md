Ragdoll physics for Max Payne (2001), Steam version 1.05. Nothing to build, no installer.

No other fix is required: the cure for `Failed to decode JPG image` on current processors is built in.

### New in 1.2.0

- Max braces and rebounds when a slow-motion shoot dodge hits a wall or furniture. Optional Active Ragdoll uses Jolt Physics to carry the impact through his joints while you aim and fire.
- A roll, jump or shoot dodge can knock down several enemies in one move. A direct hit with a hand grenade can knock an enemy down before it explodes.
- Hand grenades, M79 rounds and exploding objects can throw Max and surviving enemies off their feet. Choose which blasts affect Max and enemies separately. The camera follows Max to his landing spot and control returns when he gets up.
- Max and enemies use one of the game's four shoot dodge get-up animations based on how they land. Enemies push off with both hands. If killed while getting up, they fall from their current pose.

**All eight new settings are off by default.** See `[ShootDodge]` and `[Knockdown]` in `MaxRagdolls.txt` for examples. The four blast settings work even with `Enabled=0` under `[Knockdown]`.

### Update

Close the game and replace only the mod's `d3d8.dll`. Keep your existing `MaxRagdolls.ini` and any `d3d8.MaxRagdolls-backup.dll`. Add missing sections or settings to the INI by hand, then restart the game.

### Install

**Install it either on a vanilla game with no fixes, or only after all your fixes are installed.**

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. **Is there a `d3d8.dll` already** (dgVoodoo, DXVK)? Rename it to `d3d8.MaxRagdolls-backup.dll`. Do not overwrite it.
4. Download `MaxRagdolls-*.zip` below and extract it into the game folder.

Details, settings and uninstallation are in `MaxRagdolls.txt` inside the archive.

The `.sha256` file holds the checksum of the archive.
