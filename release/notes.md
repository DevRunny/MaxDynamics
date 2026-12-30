**MaxDynamics 1.11.0 for Max Payne 1.05 (Steam, Windows)**

### Faster level loading

- MaxDynamics decodes JPEG textures in parallel and processes them in the order the level needs them. Texture resolution stays the same.
- The game builds transparency masks and smaller texture levels faster. It skips an extra copy when unloading textures.
- Switching levels reuses up to 16 MiB of animation data. The cache clears when memory runs low.
- The loading screen redraws less often when updating the progress bar is slow.

These changes work automatically. No new settings or extra downloads are required.

### Level loading times

| Save | Early 1.11.0 test build | Final 1.11.0 test build | Time saved |
| --- | ---: | ---: | ---: |
| Docks | 7.36 s | 1.73 s | 5.63 s |
| Tutorial | 8.31 s | 1.56 s | 6.75 s |

Both runs used the same PC, HD textures and saves. Each run started with the docks, then loaded the tutorial. The table shows one loading screen per save in each build. Times vary by level, hardware and texture pack.

### Installation

Close the game. To update, replace only `d3d8.dll` next to `maxpayne.exe` with the one from **MaxDynamics-1.11.0.zip**. Keep your `MaxDynamics.ini` and any existing graphics wrapper backup.

On a first install with dgVoodoo or DXVK, rename the wrapper's `d3d8.dll` to `d3d8.MaxDynamics-backup.dll` before copying the mod.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.11.0/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.11.0/docs/settings.ru.md)
