**MaxDynamics 1.12.0-test29 for Max Payne 1.05 (Steam, Windows)**

### Changes since test28

- MaxDynamics now loads from `scripts\MaxDynamics.asi`. Graphics wrappers keep their own `d3d8.dll`.
- The archive includes [Ultimate ASI Loader v10.1.5](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/tag/v10.1.5) for Win32 as `dinput.dll`. All licence texts are in `MaxDynamics-licenses.txt`.

### Changes in test28

- Right-click a toggle's icon or name to restore its default. All 32 MaxDynamics toggles now support the same shortcut as the sliders. Locked options keep their saved values.

### Changes in test27

- Right-click any MaxDynamics slider to restore its default. The marker and number update together and the setting saves immediately. The slider tooltip now explains the shortcut.

### Changes in test26

- Show the current value in parentheses to the right of each of the 23 MaxDynamics sliders. The value follows the selection highlight and updates with the mouse or arrow keys. Workers shows `(Auto)` in automatic mode.

### Changes in test25

- Darken ragdoll shadows slightly and narrow their soft edges. Keep the light direction and the contact under the body.
- Trigger the original surface effect when a falling body hits the floor. Ignore duplicate landing cues from the death animation and preserve the usual effects for living characters.

### Changes in test24

- Project ragdoll shadows away from the main light selected for the model. Point lights, spotlights and directional lights can change the shadow of a resting body.
- Keep soft contact shadows under the body. Use the full contact shadow where no suitable light reaches the model or a wall blocks the projection.

### Changes in test23

- Add soft contact shadows under the head, torso and limbs when physics takes over. Shadows follow the body as it moves across slopes and lifts and fade as each part rises.
- Use the game's Character Shadows setting independently of Wounds. Living characters and scripted death animations keep their native shadows.

### Changes in test22

- Draw pools, smears and footprints after the last room has finished rendering. Protect the aiming dot with a small mask when the crosshair is visible.
- Restore the displayed corpse pose after animation updates and remove the projected shadows of the original fall once physics takes over. Living characters and scripted poses keep their native shadows.

### Changes in test21

- Fix disappearing pools, smears and footprints when the engine draws several groups of rooms into one view. Draw blood in the last pass and ignore clip planes left by the preceding object.
- Retry at scene end if the early floor draw fails.

### Changes in test20

- Draw floor blood before the weapon crosshair to preserve its colour.
- Keep repeated scene passes from darkening pools, smears and footprints twice in one frame. Separate render targets and viewports still receive their own pass.

### Changes in test19

- Drops stay fixed on the floor as a pool spreads or a body slides. Different parts of the rim advance at different speeds and cover the drops they reach.

### Changes in test18

- Sliding bodies leave three variations of a trail inspired by Roscoe Street. Broad bands split, thin out and merge again, leaving fine streaks and drops at the edges. The final pool spreads back over the trail.
- Pools, smears and footprints use the colour of the blood at the wound. Shoes stay clean in dry gaps between streaks.
- The renderer reuses a single mask and draws half as many triangles per trail segment.

### Changes in test17

- Fixed missed footprints during low strides and when a planted foot slides across the edge of a pool. Shoes can pick up blood from smears too.
- Footprints use the same floor geometry as the bodies. A second check runs when the scene is ready if the physics mesh is unavailable.
- Pools have rounder edges. A sliding body stretches the original pool into a wide smear that splits into uneven trails inspired by the opening of Roscoe Street.

### Changes in test16

- Max and enemies leave bloody footprints after stepping in a pool. The left and right soles pick up blood separately. Each new print grows lighter until the character steps in blood again.
- Footprints follow the angle of the shoe and the slope of the floor. The original snow effects and footstep sounds are unchanged. **Bodies > Wounds** controls the new effect.

### Changes in test15

- Blood pools spread around the points where dead bodies rest on the ground. On a slope, more blood runs downhill.
- When a body slides, the old pool stays on the floor and a smear follows the path. The streak thins out and breaks if the body leaves the ground. Moving platforms are excluded.
- The existing **Bodies > Wounds** switch controls the effect. Turning it off clears all pools and smears.

### Changes in test14

- The renderer generates blood trails and bullet marks in memory. Unidentified rounds use the Beretta patterns while keeping their own size and distance scaling.
- The menu, log and configuration now use the same name, **Wounds**. The mod reads only `[Wounds] Enabled`. Players upgrading from test11 or earlier who had disabled wounds can turn them off again in **Bodies**.

### Changes in test13

- **Wounds** moved to **Options > MaxDynamics > Bodies**, just below **Burn time**. Your saved setting still applies.
- Lead pipe and baseball bat marks are twice as wide and tall on exposed skin. Fresh marks keep their size as they darken into bruises. The single trickle keeps its original size.

### Wounds

- One switch controls all wound effects. There are 55 settings in total. Wounds are on by default.
- Hitting a dead body with a pipe or bat requests a wet impact sound even through clothing. A direct contact and the same swing's follow-up wave count once.
- Burns follow the point of contact on the body or head. Frontal burns cover the face. Characters who die from fire always receive a head burn, even if flames touched only a limb. Max's face stays clear until death.
- Long bursts now make room for new bullet holes by retiring older trails first. Each new projectile starts with a clean hit record, even when the game recycles its address.
- Bullet marks still vary with range and weapon. Blood spreads through fabric over six seconds of game time. Scrapes on exposed skin darken gradually over eight seconds. Wounds keep their positions as characters move or fall. Damage and physical reactions remain unchanged.

### Crash reports

Turn on **General > Logging** before reproducing a crash. `MaxDynamics.log` shows the last loading stage and the remaining virtual address space. When Windows reports an unhandled exception to MaxDynamics, the log includes the error code, fault address and module offset when available.

For startup crashes, set `Enabled=1` under `[Log]` in `MaxDynamics.ini` before launching the game.

### Installation

Close the game. For a clean install, extract the archive into the folder with `maxpayne.exe`.

- **Existing ASI loader.** If a compatible loader already loads plugins from `scripts`, for example through a FixPack, copy only `scripts\MaxDynamics.asi`. Use one loader. Never overwrite an unfamiliar `dinput.dll`.
- **Switching from the old DLL.** Before installing, move the old MaxDynamics `d3d8.dll` out of the game folder. If you backed up your graphics wrapper as `d3d8.MaxDynamics-backup.dll`, rename it back to `d3d8.dll`. Leave any other mod's `d3d8.dll` and your `MaxDynamics.ini` in place.
- **Updates and removal.** Replace only `scripts\MaxDynamics.asi` to update. Delete it to uninstall. Keep the loader if other mods use it.

[All settings](../docs/settings.md) · [Настройки на русском](../docs/settings.ru.md)
