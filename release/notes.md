**MaxDynamics 1.12.0 for Max Payne 1.05 (Steam, Windows)**

### Installation

MaxDynamics now runs as an ASI plugin. D3D8to9, dgVoodoo and DXVK can keep their own `d3d8.dll`.

- **Upgrading from 1.11.3 or earlier?** Close the game and move the old MaxDynamics `d3d8.dll` out of the game folder. If you saved your graphics wrapper as `d3d8.MaxDynamics-backup.dll`, rename it back to `d3d8.dll`. Leave other mods' DLLs in place.
- **Clean installation.** Extract `MaxDynamics-1.12.0.zip` into the folder containing `maxpayne.exe`. The archive includes [Ultimate ASI Loader v10.1.5](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/tag/v10.1.5) for Win32 as `dinput.dll`.
- **Already using an ASI loader?** If it loads plugins from `scripts`, copy only `scripts\MaxDynamics.asi`. Keep your existing loader and FixPack files. Never overwrite an unfamiliar `dinput.dll`.

On first launch the mod moves your existing `MaxDynamics.ini` into `scripts`. If both files exist, it uses `scripts\MaxDynamics.ini` and keeps both. The log stays next to `maxpayne.exe`.

### Wounds and shadows

- Bullets, explosions, fire and melee hits leave different marks. Wounds move with the character. Blood spreads through clothing and bruises darken over time.
- Blood pools form under bodies and flow downhill. Sliding bodies leave streaks. Max and enemies leave fading footprints after stepping in blood.
- **Options > MaxDynamics > Bodies > Wounds** controls these effects. It is on by default.
- Ragdoll shadows follow the light and the ground. They use the game's **Character Shadows** setting. When a body hits the floor, the game plays the landing effect for that surface.

### Settings

All 23 sliders show their current values. Right-click a slider or a toggle to restore its default. Changes apply immediately.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.12.0/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.12.0/docs/settings.ru.md)
