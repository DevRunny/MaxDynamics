# MaxDynamics settings

[Русская версия](settings.ru.md)

MaxDynamics reads only `MaxDynamics.ini` next to `maxpayne.exe`. If it
is missing, the mod creates it with the defaults on launch. Missing keys
also use the defaults. Restart the game after editing the file.

Enemy reactions, weapon physics and all settings under `[ShootDodge]` and
`[Knockdown]` are off by default.

| Section | Key | Default | Range | Description |
| --- | --- | --- | --- | --- |
| `[Impulse]` | `All` | `2.5` | 0 to 5 | Force of all weapons. |
| `[Impulse]` | weapon name | `1.0` | 0 to 5 | Force of one weapon. Multiplied by `All`, up to 5. |
| `[Body]` | `Weight` | `1.0` | 0.2 to 5 | Heavier bodies are harder to move. |
| `[Body]` | `Gravity` | `1.0` | 0.2 to 3 | Higher values make bodies fall faster. |
| `[Explosion]` | `AnimationTime` | `0.2` | 0 to 3 s | Length of the explosion animation before the ragdoll starts. |
| `[Molotov]` | `AnimationTime` | `2.5` | 0 to 6 s | Length of the burning animation. A bullet or grenade ends it early. |
| `[WeaponPhysics]` | `Enabled` | `0` | 0 or 1 | Simulate enemy weapon drops, disarming, magazine contents and recovery attempts. |
| `[EnemyReactions]` | `Enabled` | `0` | 0 or 1 | Let enemies react to bullet hits and moving doors. |
| `[ShootDodge]` | `Enabled` | `0` | 0 or 1 | Set to 1 to brace before impact and rebound slightly during a slow-motion shoot dodge. |
| `[ShootDodge]` | `ActiveRagdoll` | `0` | 0 or 1 | Set to 1 to simulate the impact with Jolt joint motors. Requires `Enabled=1` in this section. |
| `[ShootDodge]` | `ProneFire` | `0` | 0 or 1 | Hold fire as Max lands to keep shooting from the ground. Works with collisions off. |
| `[Knockdown]` | `Enabled` | `0` | 0 or 1 | Knock enemies down on contact during a roll, jump, shoot dodge or when an explosion throws Max into them. Works at normal speed and in slow motion. |
| `[Knockdown]` | `GrenadeImpact` | `0` | 0 or 1 | Knock enemies down on direct hits from Max's hand grenades. Requires `Enabled=1` in this section. |
| `[Knockdown]` | `GrenadeBlastEnemies` | `0` | 0 or 1 | Throw surviving enemies away from hand grenades and M79 blasts. |
| `[Knockdown]` | `GrenadeBlastPlayer` | `0` | 0 or 1 | Knock Max down with hand grenades and M79 blasts. |
| `[Knockdown]` | `ObjectBlastEnemies` | `0` | 0 or 1 | Knock enemies down when a level object deals explosion damage. |
| `[Knockdown]` | `ObjectBlastPlayer` | `0` | 0 or 1 | Knock Max down when a level object explodes. |
| `[PhysicsFixes]` | `HighFPSFix` | `1` | 0 or 1 | Stabilize takeoff above 60 FPS for Max's jumps and shoot dodges. |
| `[PhysicsFixes]` | `WorkerThreads` | `-1` | -1, 0, 1 or 2 | Jolt workers for crowds. -1 selects up to two, 0 uses only the game thread. |
| `[PhysicsFixes]` | `JumpHeight` | `1.0` | 0.25 to 2.0 | Height multiplier for Max's ordinary jumps. |
| `[PhysicsFixes]` | `ShootDodgeHeight` | `2.0` | 0.25 to 2.0 | Height multiplier for Max's shoot dodges in all directions. |
| `[Log]` | `Enabled` | `0` | 0 or 1 | Writes `MaxDynamics.log`. |

The `[Impulse]` section accepts these weapon names.

`LeadPipe`, `BaseballBat`, `Beretta`, `DualBeretta`,
`DesertEagle`, `SawedOff`, `PumpShotgun`, `Ingram`, `DualIngram`,
`ColtCommando`, `Jackhammer`, `Molotov`, `Grenade`, `M79`, `Sniper`.

## Jump physics

```ini
[PhysicsFixes]
WorkerThreads=-1
HighFPSFix=1
JumpHeight=1.0
ShootDodgeHeight=2.0
```

Set `HighFPSFix=0` to disable the timing correction. Both height settings
work independently at any FPS. Shoot dodges default to double height.
Set `ShootDodgeHeight=1.0` for the original height. Ordinary jumps use
`JumpHeight` even during bullet time. Rolls and blast reactions are unaffected.

## Enemy reactions

```ini
[EnemyReactions]
Enabled=1
```

This works with `[Knockdown]`, `[ShootDodge]` and `[WeaponPhysics]` all off.
The `ActiveRagdoll` switch under `[ShootDodge]` only affects Max's dives.

A bullet pushes the part it hits. The mod uses foot contact and the motion
of the enemy's centre of mass to decide when and where to take a step.
At a sprint, the mod limits how much forward and upward speed it takes
from the running animation. A hit to a leg lets that knee bend while
the other leg supports the body. If the upper body starts to tip while
the hips are high, both knees flex to lower the centre of mass.
The starting stance sets the threshold for loss of height, so a
crouched enemy can keep his balance.

If the next step would land on an edge, the enemy can shorten his stride
or try the other foot. He can also step sideways or onto a stair. A wound
reduces the strength of the affected joints. A wounded arm can sag, and
the other leg takes more weight after a knee hit. Strength recovers over
up to 4.5 seconds of game time. Between reactions the game controls walking.

An enemy can brace a hand on a counter or catch himself against a wall
with his forearm. If he falls, he can bend a knee, put out an arm and
shield his head. A hand supporting his weight cannot fire.

Closed doors block bodies. A moving door can push a body even after it
has settled. With enemy reactions enabled, a moving door can also push
a living enemy without dealing damage. The mod tracks up to 96 door
panels. Custom doors that the mod cannot identify may stay static.

An enemy who loses his footing can fall and get back up. Light hits to
the body or limbs let him finish getting up. The mod skips the game's
queued pain animation for a hit already handled by physics. The game still
decides damage and death. Head shots distribute the push by mass across
the body, with up to 1.8 m/s of extra recoil at the head's centre of
mass. A fatal head shot releases the muscle drives at once.
After a lighter fatal hit to the body, the enemy may finish a step as
his legs give way.

An enemy tries to cover the worst wound to his torso or pelvis, even
with both hands full. Nearby shotgun pellets count together. The game
reports the bone hit, so the mod estimates the entry point from the
bullet's path. The hand can fall short, especially high on the back.

An enemy with steady footing can still shoot if the gun points forward.
He releases a light wound sooner. A weaker follow-up hit does not
restart the same reach.
Wrist movement affects his aim. With paired Berettas or Ingrams he can
fire the gun in his other hand. With a shotgun or rifle he waits until
he has both hands back on the weapon.

Enable [weapon physics](#enemy-weapon-physics) as well to disarm survivors.
A hit to the gun or the hand holding it can knock it loose. The threshold
is 8 points of damage to the forearm or 12 to the upper arm. Hits to the
same arm within 0.12 seconds count together in proportion to these limits.
Covering a wound or falling alone leaves the gun in hand.
Grenades keep their fuse after knocking a gun loose. M79 rounds can
still explode on impact.

## Physics performance

Each body or dropped gun has a separate collision layer for the level.
Characters still collide with each other. A camera or render pass can reuse
decoded vertices and faces while the object's transform and source buffers
match. Each character keeps its own equipment exclusions and floor checks.
Identical triangle lists reuse cooked Jolt meshes. The cache holds up to
24 entries and 65,536 triangles in total. Individual meshes over 8,192
triangles bypass it. A level reset clears the cache. Distinct vertices close enough
to weld go through Jolt's standard indexing path.

Jolt takes two 1/120 s substeps per tick, with 20 velocity and 8 position
iterations. At 90 or more active rigid bodies (roughly six full ragdolls),
the solver can use up to two workers. The worker count stays at least two
below the logical processor count available to the process when possible. Player throws
with impact callbacks and smaller scenes stay on the main thread. The game
waits for the solver before reading poses or updating game objects.

Run `build\ragdoll_test.exe 60 profile` after building to measure one
second of simultaneous chest hits on a flat floor. The test also prints
checksums for the drawn bone transforms and firing decisions. Across
seven runs with two workers available, median physics cost per frame was
0.124 ms for one enemy, 0.214 ms for two, 0.367 ms for six and 1.221 ms for 24.
These timings exclude level scans,
rendering and game AI. For a live measurement, enable `[Log]` and check
the `physics`, `pose` and `reacting` fields of the frame summaries.
The 24 body slots are shared with falling enemies, knockdowns and corpses.

Run `build\ragdoll_test.exe 60 blast-profile` to test repeated explosions
with 6, 14 and 24 bodies. Use `blast-doors` to include 96 stationary
door panels outside the blast area. Each group uses one shared room, three different
rooms, then a different mesh for every body. The first draw includes
building the collision meshes from 2,048 triangles each. Subsequent
physics, pose and sleep costs are reported separately. Both profiles accept
a final `serial` argument to disable workers for comparison. Compare pose
checksums at the same FPS. The test supplies synthetic triangles and does
not measure the game's scene traversal, rendering, AI or frame rate.

In seven paired runs at 60 FPS with 14 bodies and 14 distinct meshes,
median first draw time fell from 25.34 to 15.73 ms. The median of the
slowest subsequent frame in each run fell from 9.17 to 1.33 ms. With
three distinct meshes, the first draw took 3.57 ms. These timings depend
on the machine and on how much geometry the characters share.

## Enemy weapon physics

```ini
[WeaponPhysics]
Enabled=1
```

A hit on the gun alone disarms the enemy without dealing damage.
Guns knocked loose or dropped on death react to bullets in midair and
on the ground, even in bullet time. Weapons placed by level designers
keep their original behaviour.

Max can catch the gun in flight. Its previous owner can catch a rebound
after it leaves their reach. An enemy with a spare draws it using the
game's weapon animation. Losing one of a pair leaves the other in hand.
An enemy who loses their last gun turns and runs to recover it. Wounded
enemies resume the chase after reacting to the hit. They can also take a
loaded gun dropped by another enemy once it lands. The search covers up
to eight metres within the same room. If Max gets there first, the enemy
looks for another gun or tries to reach cover.

Each drop carries its remaining magazine. Max takes as many rounds as
will fit. If his ammunition is full he can still collect a missing gun
or a second pistol. Other duplicates stay on the ground. The game's
pickup sound and HUD message distinguish a pickup from a full inventory.

The mod tracks the two hands separately for paired Berettas and Ingrams.
It uses the game's enemy drop models, which do not include a separate
flying bat or lead pipe. Set
`Enabled=0` and restart to restore the original handling of weapons.

## Firing from the ground

Set `ProneFire=1` under `[ShootDodge]` and restart the game. This works
even with `Enabled=0` in the same section and weapon physics off.

Hold fire as Max lands after a shoot dodge. He stays on the ground and
can fire in any direction. Slow motion ends at the usual time. Max gets
up as soon as you release fire or empty the magazine. With paired
Berettas or Ingrams, he can finish both magazines.

Press a movement key to get up early. You can keep holding the direction
of the dive or release it without getting up. If you reload or select
another weapon, Max gets up first and then carries out the command.

## Shoot dodge collisions

```ini
[ShootDodge]
Enabled=1
ActiveRagdoll=1
```

With Active Ragdoll on, the impact pushes the struck part of a 15-body Jolt
ragdoll. Max rebounds farther on a direct hit. Joint motors follow the
current dive animation. Both hands and the weapon move with the shoulders
while the game controls aim. The reaction fades within 0.6 seconds of game time.
Set `ActiveRagdoll=0` to keep the original brace and rebound. Models missing
the required joints automatically use that response.

The mod checks the animated head, torso and limbs against nearby walls and
furniture. The speed into the surface determines the impulse. Max can slide
along the wall, and a hit away from his centre turns his hips. Later contacts
in the same dive keep him clear without adding another impulse.

The checks use rounded shapes along the skeleton. Clothing, weapons, small
props and moving objects may still clip. The game controls landing, aiming
and firing.

## Enemy knockdown

Knockdowns work independently of wall collisions.

```ini
[Knockdown]
Enabled=1
GrenadeImpact=1
```

Each opponent in Max's path can be knocked down once per move, including
several opponents in the same frame. The impact deals no damage.
A roll sweeps the shins, while a jump or shoot dodge pushes the upper body.
When an explosion throws Max, his body can also knock over enemies outside
the blast radius. Jolt measures the speed and height of each collision.
For a surviving Max, enable `GrenadeBlastPlayer` or `ObjectBlastPlayer` for
the corresponding blast source. Direct blast reactions on enemies can stay off.

Jolt handles the fall, with brief resistance at the knees and elbows.
The mod reads the four `ShootDodge*_Getup.kf2` motions through the game's
file system. Max and his opponents can use them from the first knockdown.
The choice depends on whether the character landed face down, on his
back or on either side. Each character keeps his own position, limb
lengths and weapon. Opponents brace with both hands during the push.
If a motion is missing or uses another format, a normal shoot dodge can
supply it for the rest of the session. A two-handed rise from one knee
is the fallback. A lethal hit continues the ragdoll from the last
visible pose and its velocity.

The mod uses the skin's `AutoAimTarget` flag to identify opponents. Custom
skins can set this flag differently. A short impulse carries the opponent
away from the impact. His standing position can move up to 0.95 m toward
the landing point on clear, level ground within the same room.

With `GrenadeImpact=1`, a direct hit from Max's hand grenade can knock
an enemy down before the grenade explodes. A leg hit sweeps the shins.
Other hits push the upper body in the direction of flight. Each throw
can knock down the same enemy only once. The game still handles damage
and detonation. A survivor gets up as usual. This switch only controls
direct hits before detonation.
Setting `GrenadeImpact=0` keeps the movement knockdowns enabled.

## Surviving an explosion

All four switches work independently, even with movement knockdowns
disabled. Enable the reactions you want in the existing section.

```ini
[Knockdown]
GrenadeBlastEnemies=1
GrenadeBlastPlayer=1
ObjectBlastEnemies=1
ObjectBlastPlayer=1
```

The game must report explosion damage. The two damage radii of a hand
grenade or M79 round produce a single shove. Each uses its own multiplier
in `[Impulse]`. Level explosions use `All`. Distance and body weight affect
the shove. If a level script supplies only damage, the character recoils
backwards with a strength based on damage. A barrel that only ignites
and deals fire damage causes no knockdown.

Enemies can move up to 1.65 m and get up after about 2 to 3.1 seconds
of game time. Max tumbles freely under physics. His actions pause while
he settles and gets up. The camera follows him through the landing.
Control resumes as soon as he stands. The view stays on Max while the
game's camera catches up. The correction starts fading within 0.9 seconds
of game time, even if a close blast changed the camera distance.

On level ground Max can move up to 4 m. If a blast throws him off a
ledge, the mod looks for ground up to 64 m below him and delays his
get-up while he falls. It checks for a supported spot with room to
stand near his hips, searching out to 85 cm on small drops and 1.7 m
on high drops. If Max catches on a narrow edge during a long fall,
the mod gives him up to 2.2 extra seconds to slide off. When there is
clear space to land below, a small push helps him slip free. If no
safe spot is available, Max recovers at his last safe position.

When Max lands after a long fall under ragdoll physics, the first 5 m
cause no extra damage. Each additional metre costs 20% of his maximum
health, up to 100% at 10 m. A 7.5 m fall can therefore kill Max if he
has half his health or less. The mod applies this damage once through
the game's own fall damage routine, which handles invulnerability.
