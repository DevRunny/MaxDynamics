**MaxDynamics 1.11.2 for Max Payne 1.05 (Steam, Windows)**

### Doors and enemies

- With **Enemies > Hit reactions** enabled, doors knock enemies down only when Max pushes them. Enemies can open doors and get up without being knocked down again by the closing door.
- If an enemy opens a door toward Max, walk into it or dive against it to push back. This also works when the door gets stuck.
- Max can push the same enemy again after the enemy gets up. Holding forward won’t keep knocking them down.
- Fixed a bug that could interrupt scripted scenes when a door moved.

### Bodies in doorways

- Fixed cases where bodies sank into the floor as they landed on a threshold.
- Closing doors are less likely to trap arms and legs under the floor.

### Installation

Close the game. To update, replace only `d3d8.dll` next to `maxpayne.exe` with the one from **MaxDynamics-1.11.2.zip**. Keep your `MaxDynamics.ini` and any existing graphics wrapper backup.

On a first install with dgVoodoo or DXVK, rename the wrapper's `d3d8.dll` to `d3d8.MaxDynamics-backup.dll` before copying the mod.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.11.2/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.11.2/docs/settings.ru.md)
