**MaxDynamics 1.10.0 for Max Payne 1.05 (Steam, Windows)**

### MaxDynamics

Fixed an issue where Max could bounce off a wall or a crate before
reaching it during a shoot dodge. The high FPS fix also covers Vinnie's
rooftop jump.

Close the game. If you use dgVoodoo or DXVK, rename its `d3d8.dll` to
`d3d8.MaxDynamics-backup.dll` first. Keep any earlier backup safe.
Copy `d3d8.dll` from **MaxDynamics-1.10.0.zip** into the folder with
`maxpayne.exe`. Keep your existing `MaxDynamics.ini`.

### Optional Widescreen Fix

**WidescreenFix-1.10.0.zip** widens the view, adjusts the HUD and fills
a 16:9 screen with the menu and chapter loading screens. Comics keep their
original proportions and controls. Skip this download if you already use
another widescreen fix.

- **With MaxDynamics** put `WidescreenFix.dll` next to the mod's `d3d8.dll`.
- **On its own** back up any existing `d3d8.dll` and rename `WidescreenFix.dll`
  to `d3d8.dll` in the game folder.

[All settings](https://github.com/DevRunny/MaxDynamics/blob/v1.10.0/docs/settings.md) · [Настройки на русском](https://github.com/DevRunny/MaxDynamics/blob/v1.10.0/docs/settings.ru.md)
