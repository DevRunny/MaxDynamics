# MaxDynamics settings

[Русский](settings.ru.md)

Edit `MaxDynamics.ini` next to `maxpayne.exe` and restart the game.
For switches, `1` means on and `0` means off. Missing settings use their defaults.

## Enemy reactions and weapons

Both features are off by default. You can enable either one on its own.

```ini
[EnemyReactions]
Enabled=1

[WeaponPhysics]
Enabled=1
```

`[EnemyReactions]` lets wounded enemies stagger, brace against a wall,
fall and get back up. They try to cover their worst wound and can still
fire a pistol with the other hand. Rifles and shotguns need both hands.
Opening a door can push an enemy back without dealing damage.

`[WeaponPhysics]` lets Max shoot a gun out of an enemy’s hand and catch it
in midair. A hit on the gun alone deals no damage. Dropped guns keep the
rounds left in the magazine. Enemies can draw a spare or pick up a loaded
gun within 8 m in the same room.

Enable both features to disarm an enemy with a shot to the arm.
Hits to the same arm within 0.12 seconds count together.

- Hand holding the gun — one hit breaks the grip.
- Forearm — 8 points of damage.
- Upper arm — 12 points of damage.

## Prone fire and wall collisions

All three switches in `[ShootDodge]` are off by default.

| Setting | Effect |
| --- | --- |
| `ProneFire=1` | Max can shoot from the ground after a shoot dodge. Works even with `Enabled=0`. |
| `Enabled=1` | Max rebounds off walls and furniture or slides along them during a slow-motion shoot dodge. |
| `ActiveRagdoll=1` | The impact travels through Max’s joints. Requires `Enabled=1` in this section. |

Hold fire as Max lands to keep shooting from the ground. Release fire or
press a movement key to stand up. Max gets up when the magazine is empty
and before reloading or switching weapons. With paired guns, he can finish
both magazines.

## Enemy knockdowns

All switches in `[Knockdown]` are off by default.

| Setting | Effect |
| --- | --- |
| `Enabled=1` | Max can knock enemies down with a roll, jump or shoot dodge. Contact deals no extra damage. |
| `GrenadeImpact=1` | A direct hit from Max’s hand grenade can knock an enemy down before it explodes. Requires `Enabled=1`. |

If a blast throws Max into enemies, he can knock them down even outside
the blast radius.

## Explosions

Use `[Knockdown]` to choose who gets knocked down by each blast.
All four switches work independently, even with `Enabled=0`.

| Blast source | Knock down enemies | Knock down Max |
| --- | --- | --- |
| Hand grenades and M79 rounds | `GrenadeBlastEnemies=1` | `GrenadeBlastPlayer=1` |
| Barrels and other explosive objects | `ObjectBlastEnemies=1` | `ObjectBlastPlayer=1` |

After a blast, you regain control when Max stands. If the blast throws him
off a ledge, each metre beyond the first 5 m costs 20% of his maximum
health, up to 100% at 10 m. Invulnerability still works.

## Jumps and performance

| Default in `[PhysicsFixes]` | Effect |
| --- | --- |
| `HighFPSFix=1` | Corrects jump height above 60 FPS without limiting the frame rate. |
| `JumpHeight=1.0` | Keeps normal jumps at their original height, even in bullet time. |
| `ShootDodgeHeight=2.0` | Doubles the height of shoot dodges in all directions. |
| `WorkerThreads=-1` | The mod automatically selects up to two extra threads for physics in crowded scenes. |

Both height multipliers work at any frame rate, even with `HighFPSFix=0`.
They accept values from `0.25` to `2.0`. Use `1.0` for the original height
or `2.0` for double height.

Set `WorkerThreads=0` to keep physics on the game thread.
Use `1` or `2` to limit the number of extra threads.

## Weapon force

Under `[Impulse]`, `All` sets the force for every weapon. It defaults to `2.5`.
Each weapon has its own multiplier, which defaults to `1.0`. Both accept
values from `0` to `5`. The mod multiplies them and caps the result at `5`.

This example doubles the pump shotgun’s push.

```ini
[Impulse]
All=2.5
PumpShotgun=2.0
```

To disable its push, set `PumpShotgun=0`.

### Weapon names

`LeadPipe`, `BaseballBat`, `Beretta`, `DualBeretta`, `DesertEagle`, `SawedOff`,
`PumpShotgun`, `Ingram`, `DualIngram`, `ColtCommando`, `Jackhammer`, `Molotov`,
`Grenade`, `M79`, `Sniper`.

## Weight, gravity and death animations

| Section | Default | Range | Effect |
| --- | --- | --- | --- |
| `[Body]` | `Weight=1.0` | 0.2–5 | Lighter bodies fly farther. |
| `[Body]` | `Gravity=1.0` | 0.2–3 | Higher values make bodies fall faster. |
| `[Explosion]` | `AnimationTime=0.2` | 0–3 s | Length of the death animation after a blast. |
| `[Molotov]` | `AnimationTime=2.5` | 0–6 s | Length of the burning animation. A bullet or grenade can end it early. |

Set `AnimationTime=0` to start ragdoll physics immediately.

## Logging

Logging is off by default (`Enabled=0`). To report a problem, set `Enabled=1`
in `[Log]`, restart the game and reproduce the issue. Attach `MaxDynamics.log`
from the game folder to your [report on GitHub](https://github.com/DevRunny/MaxDynamics/issues).
