Ragdoll physics for Max Payne (2001), Steam version 1.05. Nothing to build, no installer.

No other fix is required: the cure for `Failed to decode JPG image` on current processors is built in.

### New in 1.1.0

- Joints of a body bend only as far as human joints do.
- Arms and legs no longer pass through the rest of the body.
- Bodies no longer fall through the floor at some edges.

To update from an earlier version, overwrite `d3d8.dll`. Settings are kept.

### Install

**Install it either on a vanilla game with no fixes, or only after all your fixes are installed.**

1. Close the game.
2. Open the game folder, the one with `maxpayne.exe`.
3. **Is there a `d3d8.dll` already** (dgVoodoo, DXVK)? Rename it to `d3d8.MaxRagdolls-backup.dll`. Do not overwrite it.
4. Download `MaxRagdolls-*.zip` below and extract it into the game folder.

Details, settings and uninstallation are in `MaxRagdolls.txt` inside the archive.

The `.sha256` file holds the checksum of the archive.
