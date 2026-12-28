# MaxDynamics settings

[Русский](settings.ru.md)

Edit `MaxDynamics.ini` next to `maxpayne.exe` and restart the game.
For switches, `1` means on and `0` means off. Missing settings use their defaults.

| Section | Key | Default | Range | Description |
| --- | --- | --- | --- | --- |
| `[Impulse]` | `All` | `2.5` | 0 to 5 | Force multiplier for all weapons. |
| `[Impulse]` | weapon name | `1.0` | 0 to 5 | Force multiplier for one weapon. |
| `[Body]` | `Weight` | `1.0` | 0.2 to 5 | Heavier bodies are harder to move. |
| `[Body]` | `Gravity` | `1.0` | 0.2 to 3 | Higher values make bodies fall faster. |
| `[Explosion]` | `AnimationTime` | `0.2` | 0 to 3 s | Length of the death animation after a blast. |
| `[Molotov]` | `AnimationTime` | `2.5` | 0 to 6 s | Length of the burning animation. |
| `[WeaponPhysics]` | `Enabled` | `0` | 0 or 1 | Max can shoot guns out of enemies’ hands. |
| `[WeaponPhysics]` | `HoldWeaponOnDeath` | `1` | 0 or 1 | Enemies can briefly hold on to a gun after death. Requires `WeaponPhysics` and `EnemyReactions`. |
| `[EnemyReactions]` | `Enabled` | `0` | 0 or 1 | Enemies react to bullet hits and moving doors. |
| `[EnemyReactions]` | `NearMissReactions` | `1` | 0 or 1 | Enemies duck when a bullet passes close by. Requires `Enabled=1`. |
| `[EnemyReactions]` | `FatalReactions` | `1` | 0 or 1 | A dying enemy can finish a step or brace against a wall. Requires `Enabled=1`. |
| `[ShootDodge]` | `Enabled` | `0` | 0 or 1 | Max rebounds off walls and furniture during a shoot dodge. |
| `[ShootDodge]` | `ActiveRagdoll` | `0` | 0 or 1 | Impacts travel through Max’s joints. Requires `Enabled=1`. |
| `[ShootDodge]` | `ProneFire` | `0` | 0 or 1 | Max can shoot from the ground after a shoot dodge. |
| `[Knockdown]` | `Enabled` | `0` | 0 or 1 | Max can knock enemies over with a roll, jump or shoot dodge. |
| `[Knockdown]` | `GrenadeImpact` | `0` | 0 or 1 | A grenade can knock an enemy down on contact. Requires `Enabled=1`. |
| `[Knockdown]` | `GrenadeBlastEnemies` | `0` | 0 or 1 | Hand grenades and M79 blasts knock down enemies. |
| `[Knockdown]` | `GrenadeBlastPlayer` | `0` | 0 or 1 | Hand grenades and M79 blasts knock down Max. |
| `[Knockdown]` | `ObjectBlastEnemies` | `0` | 0 or 1 | Exploding objects knock down enemies. |
| `[Knockdown]` | `ObjectBlastPlayer` | `0` | 0 or 1 | Exploding objects knock down Max. |
| `[PhysicsFixes]` | `HighFPSFix` | `1` | 0 or 1 | Corrects jump height above 60 FPS. |
| `[PhysicsFixes]` | `WorkerThreads` | `-1` | -1, 0, 1 or 2 | Extra physics threads in crowded scenes. `-1` selects up to two. |
| `[PhysicsFixes]` | `JumpHeight` | `1.0` | 0.25 to 2.0 | Height multiplier for normal jumps. |
| `[PhysicsFixes]` | `ShootDodgeHeight` | `2.0` | 0.25 to 2.0 | Height multiplier for shoot dodges. |
| `[Log]` | `Enabled` | `0` | 0 or 1 | Writes `MaxDynamics.log` in the game folder. |

## Enemy reactions and weapons

You can enable enemy reactions and weapon physics separately.

```ini
[EnemyReactions]
Enabled=1
NearMissReactions=1
FatalReactions=1

[WeaponPhysics]
Enabled=1
HoldWeaponOnDeath=1
```

`[EnemyReactions]` lets wounded enemies stagger, brace against a wall,
fall and get back up. They try to cover their worst wound and can still
fire a pistol with the other hand. They can keep firing as their knees
give way if they can still aim. Rifles and shotguns need both hands.
Opening a door can push an enemy back without dealing damage.

Enemies duck and turn away when a bullet passes close to the head or
shoulders or hits a surface near the face. They stay low under sustained fire.
Bosses flinch only at the start of a burst. Near misses don’t affect
accuracy or rate of fire.

After a fatal hit to the torso or pelvis, the knees gradually give way.
A fatal headshot or a heavy impact makes the body go limp immediately.

Bosses flinch briefly when shot. Bullets can’t knock them down or
interrupt their recovery after a blast.

With `[WeaponPhysics]` enabled, shoot an enemy’s gun to knock it loose.
Only the Beretta (single or dual), Desert Eagle and sniper rifle can
disarm enemies. Bosses can’t be disarmed.

A hit on the gun alone deals no damage. Max can catch it in midair.
Dropped guns keep the rounds left in the magazine.

With both sections enabled, Max can pick up a gun while the dead enemy
still holds it. An injured arm lets go sooner. Each hand can release
its pistol separately. The right hand holds on to a rifle or shotgun.
This also works with `FatalReactions=0`.

Disarm an enemy within 3 m of Max and he charges with a lead pipe or
baseball bat. If he still has a second pistol, he keeps shooting.

If disarmed more than 3 m from Max, the enemy draws a spare or looks
for a loaded gun within 8 m in the same room. If he finds none, he draws
a pipe or bat. He also switches to melee if Max comes within 3 m during
the search.

On a clear path, an enemy can roll forward once to reach a gun faster.
While one enemy rolls, the others keep running.

Enemies who run out of ammo follow the same search rules at any distance.
Enemies with unlimited ammo keep it.

An enemy with a pipe or bat can pick up a loaded gun along the way
at any distance from Max. He keeps fighting with the pipe or bat up close.
When Max is at least 6 m away, the enemy draws the gun and resumes firing.

Enemies swing only at Max and wait for allies to move out of the way.
They swing a pipe within 1.6 m and a bat within 1.9 m.

Enable both features to disarm an enemy with a shot to the arm.
Hits to the same arm within 0.12 seconds count together.

- Hand holding the gun — one hit breaks the grip.
- Forearm — 8 points of damage.
- Upper arm — 12 points of damage.

## Prone fire

With `ProneFire=1`, hold fire as Max lands. Release fire or press a movement
key to stand up. Max gets up when the magazine is empty and before reloading
or switching weapons. With paired guns, he can finish both magazines.

This enables prone fire with wall collisions off.

```ini
[ShootDodge]
Enabled=0
ProneFire=1
```

## Knockdowns and explosions

With `Enabled=1` in `[Knockdown]`, Max can knock down several enemies in one
move. Contact deals no extra damage. If a blast throws Max into enemies,
he can knock them down even outside the blast radius.
Enemies who fall off a ledge get up on the lower floor if there’s room to stand.

All four blast switches work independently, even with `Enabled=0`.
This example lets hand grenades and M79 blasts knock down only enemies.

```ini
[Knockdown]
GrenadeBlastEnemies=1
GrenadeBlastPlayer=0
```

You regain control when Max stands. If a blast throws him off a ledge,
each metre beyond the first 5 m costs 20% of his maximum health, up to
100% at 10 m. Invulnerability still works.

## Jumps and performance

Shoot dodges default to double height. For the original height, set
`ShootDodgeHeight=1.0` in `[PhysicsFixes]`. `JumpHeight` controls normal
jumps, even in bullet time. Both settings work at any frame rate,
even with `HighFPSFix=0`.

The mod can use extra threads for physics in crowded scenes.

- `WorkerThreads=-1` — The mod automatically selects up to two extra threads.
- `WorkerThreads=0` — Physics runs on the game thread only.
- `WorkerThreads=1` or `WorkerThreads=2` — Limit the mod to one or two extra threads.

## Weapon force

The mod multiplies `All` by the weapon’s setting and caps the result at `5`.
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

## Death animations

`AnimationTime` sets how many seconds the animation plays before ragdoll
physics takes over. Set it separately in `[Explosion]` and `[Molotov]`.
Use `0` for an immediate switch. A bullet or grenade can cut the burning
animation short.

## Logging

Logging is off by default (`Enabled=0`). To report a problem, set `Enabled=1`
in `[Log]`, restart the game and reproduce the issue. Attach `MaxDynamics.log`
from the game folder to your [report on GitHub](https://github.com/DevRunny/MaxDynamics/issues).
