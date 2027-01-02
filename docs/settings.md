# MaxDynamics settings

[Русский](settings.ru.md)

Pause the game and open **Options > MaxDynamics**. All 55 settings are
built into the game's menu. Changes take effect without a restart and
save automatically to `scripts\MaxDynamics.ini` next to `MaxDynamics.asi`.

All 23 sliders show the current setting in parentheses on the right.
The value updates when you drag the marker or use the arrow keys.
For example, All weapons shows `(2.5)` at its default setting. Workers
shows `(Auto)` when the game chooses the number of physics workers.

Right-click a slider's marker or track, or a toggle's icon or name, to
restore the default for that setting. The change saves immediately.
Holding the button while moving across other settings leaves them unchanged.
To reset a locked option, first enable the settings it depends on.

| Page | Settings |
| --- | --- |
| Enemies | Turn on Hit reactions for Near misses and Fatal hits. Death grip requires both Hit reactions and Weapon physics. |
| Enemies > Disarm weapons | Choose which guns Max can use to disarm enemies. Requires Weapon physics. |
| Bosses | Bullet knockdown requires Hit reactions. Blast knockdown uses Blasts vs foes and Props vs foes. Disarm requires Weapon physics. |
| Shoot dodge | Turn on Wall impacts for Active ragdoll. Dive height and Prone fire work independently. |
| Knockdowns | The Knockdowns switch controls all six options. Grenade hit requires Body contact. Blasts vs foes, Blasts vs Max, Props vs foes and Props vs Max work independently of Body contact. |
| Bodies | Weight, Gravity, Blast time, Burn time, [Wounds](#wounds). |
| Impulse | Impulse, All weapons, Lead pipe, Baseball bat, Beretta, Dual Berettas, Desert Eagle, Sawed-off, Pump shotgun, Jackhammer. |
| Impulse > More weapons | Ingram, Dual Ingrams, Colt Commando, Sniper rifle, Grenade, M79, Molotov. |
| General | Jump height, High FPS fix, Workers, Logging. |

When a required option is off, dependent switches show **Off** and stay
locked. Turn it back on to restore their saved values.

**Wall impacts** makes Max brace against walls and furniture during a shoot
dodge in slow motion. **Active ragdoll** simulates the impact through his
joints. **Body contact** lets him knock down enemies in the same dive.
Changes to wall impacts and active ragdoll apply to the next dive.

## INI settings

On first launch, MaxDynamics moves `MaxDynamics.ini` from the game folder
to `scripts` unless a file with that name already exists there. If both
files exist, it keeps both and uses the one in `scripts`. If neither exists,
it creates one with default settings.

The game reads manual edits to `scripts\MaxDynamics.ini` on the next launch.
For switches, `1` means on and `0` means off. Missing settings use their defaults.

| Section | Key | Default | Range | Description |
| --- | --- | --- | --- | --- |
| `[Impulse]` | `Enabled` | `1` | 0 or 1 | Set to `0` to turn off hit force and keep all multipliers. |
| `[Impulse]` | `All` | `2.5` | 0 to 5 | Force multiplier for all weapons. |
| `[Impulse]` | weapon name | `1.0` | 0 to 5 | Force multiplier for one weapon. |
| `[Body]` | `Weight` | `1.0` | 0.2 to 5 | Heavier bodies are harder to move. |
| `[Body]` | `Gravity` | `1.0` | 0.2 to 3 | Higher values make bodies fall faster. |
| `[Wounds]` | `Enabled` | `1` | 0 or 1 | Show wounds, bruises, burns, blood trails, pools and bloody footprints. |
| `[Explosion]` | `AnimationTime` | `0.2` | 0 to 3 s | Length of the death animation after a blast. |
| `[Molotov]` | `AnimationTime` | `2.5` | 0 to 6 s | Length of the burning animation. |
| `[WeaponPhysics]` | `Enabled` | `0` | 0 or 1 | Max can shoot guns out of enemies’ hands. |
| `[WeaponPhysics]` | `HoldWeaponOnDeath` | `1` | 0 or 1 | Enemies can briefly hold on to a gun after death. Requires `WeaponPhysics` and `EnemyReactions`. |
| `[DisarmWeapons]` | [Gun name](#disarm-weapons) | Varies | 0 or 1 | Shots from this gun can disarm enemies. Requires `WeaponPhysics`. |
| `[EnemyReactions]` | `Enabled` | `0` | 0 or 1 | Enemies react to bullet hits. Max can knock them down with a door. |
| `[EnemyReactions]` | `NearMissReactions` | `1` | 0 or 1 | Enemies duck when a bullet passes close by. Requires `Enabled=1`. |
| `[EnemyReactions]` | `FatalReactions` | `1` | 0 or 1 | A dying enemy can finish a step or brace against a wall. Requires `Enabled=1`. |
| `[Bosses]` | `BulletKnockdowns` | `0` | 0 or 1 | Bullets can knock bosses down. Requires `EnemyReactions`. |
| `[Bosses]` | `BlastKnockdowns` | `1` | 0 or 1 | Applies the enemy blast settings to bosses. Turn it off to prevent blast knockdowns without changing damage. |
| `[Bosses]` | `Disarm` | `0` | 0 or 1 | Max can shoot weapons out of bosses’ hands. Requires `WeaponPhysics`. |
| `[ShootDodge]` | `Enabled` | `0` | 0 or 1 | Max rebounds off walls and furniture during a shoot dodge. |
| `[ShootDodge]` | `ActiveRagdoll` | `0` | 0 or 1 | Impacts travel through Max’s joints. Requires `Enabled=1`. |
| `[ShootDodge]` | `ProneFire` | `0` | 0 or 1 | Max can shoot from the ground after a shoot dodge. |
| `[Knockdown]` | `MasterEnabled` | `1` | 0 or 1 | Turns all six settings below on or off as a group. Keeps their individual values. |
| `[Knockdown]` | `Enabled` | `0` | 0 or 1 | Max can knock enemies over with a roll, jump or shoot dodge. |
| `[Knockdown]` | `GrenadeImpact` | `0` | 0 or 1 | A grenade can knock an enemy down on contact. Requires `Enabled=1`. |
| `[Knockdown]` | `GrenadeBlastEnemies` | `0` | 0 or 1 | Hand grenades and M79 blasts knock down enemies. |
| `[Knockdown]` | `GrenadeBlastPlayer` | `0` | 0 or 1 | Hand grenades and M79 blasts knock down Max. |
| `[Knockdown]` | `ObjectBlastEnemies` | `0` | 0 or 1 | Exploding objects knock down enemies. |
| `[Knockdown]` | `ObjectBlastPlayer` | `0` | 0 or 1 | Exploding objects knock down Max. |
| `[PhysicsFixes]` | `HighFPSFix` | `1` | 0 or 1 | Keeps Max's jumps and Vinnie's rooftop jump consistent above 60 FPS. |
| `[PhysicsFixes]` | `WorkerThreads` | `-1` | -1, 0, 1 or 2 | Extra physics threads in crowded scenes. `-1` selects up to two. |
| `[PhysicsFixes]` | `JumpHeight` | `1.0` | 0.25 to 2.0 | Height multiplier for normal jumps. |
| `[PhysicsFixes]` | `ShootDodgeHeight` | `2.0` | 0.25 to 2.0 | Height multiplier for shoot dodges. |
| `[Log]` | `Enabled` | `0` | 0 or 1 | Writes `MaxDynamics.log` in the game folder. |

## Wounds

**Options > MaxDynamics > Bodies > Wounds** controls all wound effects.

The switch is on by default. Turning it off clears all current marks and
blood trails, and disables the extra wet impact sound of pipe and bat hits on dead bodies.
Turning it back on enables effects for subsequent hits. Pools can form again under existing bodies.

- Max and enemies leave bloody footprints after stepping in a pool or smear. Each shoe
  picks up blood separately. New prints fade as the character walks.
  Turning Wounds off clears the prints and cleans both shoes.
- On stationary floors, pools grow around the drops where they landed. When a body slides,
  it pulls the pool into uneven streaks with gaps and scattered drops.
  The trail breaks when the body leaves the floor. Pools, smears and
  footprints share the colour of the blood around the wound.
- Floor blood draws once per view after the last room. A small mask protects the visible aiming dot.
- Bullet and pellet marks vary with the weapon and distance. Blood spreads
  through clothes around the hole over six seconds of game time.
- Pipe and bat hits on exposed skin leave red marks that darken into
  bruises over eight seconds of game time. The larger marks still produce one thin trickle.
- Fire leaves dry burns where it touches the body or head.
  Characters who die from fire always receive a head burn.
- Blood can keep flowing after death, and new hits can leave marks.
  Max's face stays clear while he is alive.

In `scripts\MaxDynamics.ini`, set `Enabled=1` or `Enabled=0` under `[Wounds]`.
If the key is missing, wounds are on. Changing the switch saves just this
key and leaves unrelated sections and comments intact.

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
Max can knock an enemy down by pushing a door open. If an enemy opens it toward
Max, walk into the door to push back. Neither move deals damage.
Doors that close automatically or move during scripted scenes leave enemies standing.

Enemies duck and turn away when a bullet passes close to the head or
shoulders or hits a surface near the face. They stay low under sustained fire.
Bosses flinch only at the start of a burst. Near misses don’t affect
accuracy or rate of fire.

After a fatal hit to the torso or pelvis, the knees gradually give way.
A fatal headshot or a heavy impact makes the body go limp immediately.

By default, bosses flinch briefly when shot. Turn on **Bosses > Bullet knockdown**
to let them lose their balance like other enemies.

**Bosses > Blast knockdown** is on by default. In **Knockdowns**, **Blasts vs foes**
controls grenades and M79 rounds. **Props vs foes** controls exploding objects.
Turn off **Blast knockdown** to exclude bosses from both. Damage and direct
grenade hits before detonation stay the same.

### Disarm weapons

Turn on **Enemies > Weapon physics** and open **Enemies > Disarm weapons**.
Choose which guns Max can fire to knock a weapon out of an enemy’s hand.
Each switch applies to direct hits on the gun and shots to the arm.
Arm hits also require **Hit reactions**. For bosses, turn on **Bosses > Disarm**.

| Menu | Key in `[DisarmWeapons]` | Default |
| --- | --- | --- |
| Beretta | `Beretta` | `1` |
| Dual Berettas | `DualBeretta` | `1` |
| Desert Eagle | `DesertEagle` | `1` |
| Sawed-off | `SawedOff` | `0` |
| Pump shotgun | `PumpShotgun` | `0` |
| Ingram | `Ingram` | `0` |
| Dual Ingrams | `DualIngram` | `0` |
| Colt Commando | `ColtCommando` | `0` |
| Jackhammer | `Jackhammer` | `0` |
| Sniper rifle | `Sniper` | `1` |

If your INI has no `[DisarmWeapons]` section, these defaults keep the previous
behaviour. Turn off all ten switches to disable disarming while keeping
weapon physics, pickups and drops on death.

Hits from selected guns to the same arm within 0.12 seconds count together.

- Hand holding the gun — one hit breaks the grip.
- Forearm — 8 points of damage.
- Upper arm — 12 points of damage.

### Weapon drops and pickups

A boss can keep shooting with a second pistol or a spare gun. Otherwise,
he tries to pick up a gun even at close range. If he can’t find one,
he draws a pipe or bat.

A hit on the gun alone deals no damage. Max can catch it in midair.
Dropped guns keep the rounds left in the magazine.

With **Death grip** on, Max can pick up a gun while the dead enemy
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

With `MasterEnabled=1` and `Enabled=1` in `[Knockdown]`, Max can knock down several enemies in one
move. Contact deals no extra damage. If a blast throws Max into enemies,
he can knock them down even outside the blast radius.
Enemies who fall off a ledge get up on the lower floor if there’s room to stand.

With `MasterEnabled=1`, all four blast switches work even with `Enabled=0`.
This example lets hand grenades and M79 blasts knock down only enemies.

```ini
[Knockdown]
MasterEnabled=1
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

The **Impulse** switch sets `Enabled` in `[Impulse]`. Setting `Enabled=0` has the
same effect as `All=0` and keeps your multipliers. In both cases, explosions
still deal damage but cannot knock characters down. To turn off the push
from grenades or M79 rounds alone, set that weapon's slider to zero.

With **Impulse** on, the mod multiplies **All weapons** (`All`) by the
weapon’s setting and caps the result at `5`.
This example doubles the pump shotgun’s push.

```ini
[Impulse]
Enabled=1
All=2.5
PumpShotgun=2.0
```

To disable its push, set `PumpShotgun=0`.

### Weapon names

`LeadPipe`, `BaseballBat`, `Beretta`, `DualBeretta`, `DesertEagle`, `SawedOff`,
`PumpShotgun`, `Ingram`, `DualIngram`, `ColtCommando`, `Jackhammer`, `Molotov`,
`Grenade`, `M79`, `Sniper`.

## Death animations

Living characters and scripted death animations keep their native shadows.
Once the first ragdoll pose appears, the mod restores that pose after each
animation update. With **Character Shadows** enabled, shadows follow the
head, torso and limbs across the floor. Their direction follows the first
suitable light in the game's priority list for the model. The farther a
part rises off the floor, the farther its shadow moves and the more it
fades. A contact shadow remains under the body in ambient light.
These shadows work with **Wounds** off.

When a ragdoll hits the floor, the mod requests the original landing effect
at the impact point. The game selects the effect for the surface. A body
sliding across the floor does not trigger a second puff. This works even
when weapon physics, character shadows and wound effects are off.

`AnimationTime` sets how many seconds the animation plays before ragdoll
physics takes over. Set it separately in `[Explosion]` and `[Molotov]`.
Use `0` for an immediate switch. A bullet or grenade can cut the burning
animation short.

## Logging

Turn on **General > Logging** and reproduce the problem. Attach `MaxDynamics.log`
from the game folder to your [report on GitHub](https://github.com/DevRunny/MaxDynamics/issues).
For problems during startup, set `Enabled=1` in `[Log]` before launching the game.

The log shows which graphics wrapper loaded, the last loading stage and
how much virtual address space was free. If MaxDynamics sees an unhandled
exception, it records the error code, fault address and module offset when
available. The log stays on your computer.
