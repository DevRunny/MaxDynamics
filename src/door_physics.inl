namespace {
// One shared kinematic body per door. Keep leaf movement independent of
// the private static meshes and the number of characters in the room.
struct Door {
    const void* key = nullptr;
    const PlatformMesh* platform = nullptr;
    unsigned revision = 0;
    BodyID body;
    Vec3 half = Vec3::sZero();
    Vec3 velocity = Vec3::sZero(), step = Vec3::sZero();
    Mat44 current = Mat44::sIdentity(), target = Mat44::sIdentity();
    bool moving = false, failed = false, reportedMove = false, reportedBlock = false;
    int playerPush = 0, hits = 0;
    void* struck[8] = {};
};
Door g_doors[MAX_DOORS];
int g_doorCount;
int g_platformSlots[MAX_PLATFORMS], g_platformCount;

#include "platform_physics.inl"

// Animation takeover, blast line of sight and foot placement need the
// current panel too. Only test boxes close to the query segment.
bool door_surface(Vec3Arg from, Vec3Arg way, float& fraction, Vec3& normal) {
    bool found = false;
    if (!g_doorCount)
        return false;
    Vec3 mid = from + way * .5f;
    Vec3 half = way.Abs() * .5f;
    for (int i = 0; i < g_doorCount; ++i) {
        const Door& door = g_doors[i];
        Vec3 gap = (mid - door.current.GetTranslation()).Abs() - half;
        if (door.platform ? gap.ReduceMax() > door.half.Length() :
            gap.GetY() > door.half.GetY() || max(gap.GetX(), gap.GetZ()) > door.half.GetX() + door.half.GetZ())
            continue;
        const Body* body = door.body.IsInvalid() ? nullptr : read_part(door.body);
        if (!body)
            continue;
        auto shape = body->GetTransformedShape();
        RRayCast ray(from, way);
        RayCastResult result;
        result.mFraction = fraction;
        if (shape.CastRay(ray, result) && result.mFraction > 0) {
            fraction = result.mFraction;
            normal = shape.GetWorldSpaceSurfaceNormal(result.mSubShapeID2, ray.GetPointOnRay(fraction));
            found = true;
        }
    }
    return found;
}

void forget_doors() {
    for (int i = 0; i < g_doorCount; ++i)
        drop_body(g_doors[i].body);
    g_doorCount = 0;
    g_platformCount = 0;
}

// The game's standing collider can stop a door before the narrower
// physical chest touches it. Measure the closing speed at the contact
// point, including the angular motion of a hinged leaf.
bool door_approaching(Mat44Arg from, Mat44Arg to, Vec3Arg half, Vec3Arg at, float radius,
                      float seconds, bool blocked, Vec3& normal, float& speed) {
    Vec3 local = from.InversedRotationTranslation() * at;
    if (std::abs(local.GetY()) > half.GetY() ||
        (!blocked && std::abs(local.GetX()) > half.GetX() + .18f))
        return false;
    Vec3 edge = Vec3::sMin(half, Vec3::sMax(-half, local));
    Vec3 p = from * edge;
    Vec3 sweep = horizontal(to * edge - p);
    float length2 = sweep.LengthSq();
    if (!(length2 > 1.e-10f && length2 < Square(.40f + seconds * 12)))
        return false;
    Vec3 way = from.Multiply3x3(local - edge);
    normal = way.NormalizedOr(from.GetAxisZ() * (local.GetZ() < 0 ? -1.f : 1.f));
    float closing = normal.Dot(sweep);
    if (!(closing > seconds * .025f))
        return false;
    float t = Clamp(way.Dot(sweep) / length2, 0.f, 1.f);
    float reach = Clamp(radius, .245f, .48f) + (blocked ? .08f : .012f);
    if (!((way - sweep * t).LengthSq() <= Square(reach)))
        return false;
    speed = min(2.4f, closing / max(seconds, .0001f));
    return true;
}

// A native pose can put an arm through a closed leaf. Let only the
// already intersecting parts leave through its back face on takeover.
// The front face, other doors and other characters remain solid.
bool reverse_door_contact(const Body& a, const Body& b, Vec3Arg axis) {
    bool first = a.GetObjectLayer() == kDoor;
    const Body& part = first ? b : a;
    const Body& panel = first ? a : b;
    ObjectLayer layer = part.GetObjectLayer();
    if (layer < kDollLayers || layer >= kGunLayers || !(layer & 1))
        return false;
    const Doll& d = g_doll[(layer - kDollLayers) / 2];
    const Reaction& r = d.reaction;
    if (!r.doorOverlap || !r.active || !d.down || d.age > .22f || d.born != part.GetUserData() ||
        panel.GetUserData() != reinterpret_cast<uintptr_t>(r.doorKey))
        return false;
    uint32 index = part.GetCollisionGroup().GetSubGroupID();
    float toward = r.doorOut.Dot(first ? axis : -axis);
    return index < RAGDOLL_PARTS && (r.doorOverlap & (1u << index)) &&
        toward < 0 && Square(toward) > .25f * axis.LengthSq();
}

void door_impulse(Doll& d, const Door& door, Mat44Arg from, Vec3Arg normal, float speed, bool counter) {
    // Transfer momentum once at the controller boundary. An opening
    // leaf that keeps moving will catch up through ordinary Jolt contacts.
    BodyInterface& bi = g_world->GetBodyInterface();
    Vec3 incoming = horizontal(bi.GetLinearVelocity(d.body[kPelvis]));
    float along = incoming.Dot(normal);
    // Keep glancing swings and gentle pressure recoverable. When Max
    // drives the panel into its opener, unload the feet and check the
    // actor's sideways stride so he clears the jamb.
    bool hard = counter && speed >= 1.55f;
    float gain = Clamp(min(hard ? 3.7f : 1.90f, 1.55f * speed) - along, 0.f, hard ? 4.2f : 2.f);
    Vec3 transfer = normal * gain;
    if (hard) {
        Vec3 lateral = incoming - normal * along;
        transfer += Vec3::sAxisY() * .52f - lateral * min(.75f, 1.f / max(1.f, lateral.Length()));
        d.reaction.doorFall = true;
    }
    Vec3 out = from.GetAxisZ();
    if (normal.Dot(out) < 0)
        out = -out;
    d.reaction.doorKey = door.key;
    d.reaction.doorOut = out;
    d.reaction.doorStart = d.rise.feet;
    for (int i = 0; i < RAGDOLL_PARTS; ++i) {
        if (d.body[i].IsInvalid())
            continue;
        Mat44 pose = body_matrix(d.body[i]);
        auto behind = [&](Vec3Arg point) { return out.Dot(pose * point - from.GetTranslation()) < 0; };
        if (behind(d.axis_a[i]) || behind(d.axis_b[i]) ||
            (i == kTorso && d.shoulders && (behind(d.shoulder_a) || behind(d.shoulder_b))))
            d.reaction.doorOverlap |= 1u << d.group_of[i];
        float weight = i == kTorso ? 1.25f : i >= kUpLegR ? (hard ? .85f : .65f) : 1.f;
        bi.AddImpulse(d.body[i], transfer * (weight * kMass[i]));
    }
}

// Test the opener's standing capsule against the finite panel, including
// the free edge. A rejected return can end closer than its accepted pose.
bool counter_contact(Mat44Arg panel, Vec3Arg half, Vec3Arg target, float radius, int side) {
    Vec3 local = panel.InversedRotationTranslation() * target;
    float gap = local.GetZ() * side;
    float edge = max(0.f, std::abs(local.GetX()) - half.GetX());
    float reach = Clamp(radius, .245f, .48f) + .12f;
    return gap > 0 && std::abs(local.GetY()) <= half.GetY() &&
        Square(max(0.f, gap - half.GetZ())) + Square(edge) <= Square(reach);
}

void push_opponents(Door& door, Mat44Arg previous, float seconds, const DoorBlock* blocked) {
    if (!door.playerPush || !game_reactions_ready())
        return;
    bool counter = blocked && blocked->counterSpeed > 0;
    bool& reported = blocked ? door.reportedBlock : door.reportedMove;
    bool trace = counter && !reported && config_log();
    if (!reported && config_log()) {
        Vec3 at = previous.GetTranslation();
        game_log("door %p at %.2f %.2f %.2f %s actor %p", door.key, at.GetX(), at.GetY(), at.GetZ(),
                 blocked ? "blocked" : "moving", blocked ? blocked->actor : nullptr);
        reported = true;
    }
    if (blocked)
        ragdoll_observe(blocked->actor);
    bool candidate = false;
    for (auto& h : g_seen) {
        void* actor = h.actor;
        if (door.hits == std::size(door.struck))
            break;
        if (!actor || actor == game_player() || h.seen > .12f || find(actor) >= 0 ||
            std::find(door.struck, door.struck + door.hits, actor) != door.struck + door.hits)
            continue;
        bool rejected = blocked && actor == blocked->actor;
        if (counter && !rejected)
            continue;
        float at[3], radius, speed;
        Vec3 normal;
        if (!game_skeleton_matches(actor, &h.skel) || !game_knock_target(actor, at, &radius))
            continue;
        Mat44 from = rejected ? load(blocked->accepted) : previous;
        Mat44 to = rejected ? load(blocked->attempted) : door.target;
        Vec3 target(at[0], at[1], at[2]);
        if (counter) {
            candidate = true;
            if (trace) {
                Vec3 local = from.InversedRotationTranslation() * target;
                game_log("door counter %p opener %p at %.2f %.2f gap %.3f across %.3f radius %.3f speed %.2f",
                         door.key, actor, at[0], at[2], local.GetZ() * door.playerPush, local.GetX(),
                         radius, blocked->counterSpeed);
            }
            if (!counter_contact(from, door.half, target, radius, door.playerPush)) {
                if (!counter_contact(to, door.half, target, radius, door.playerPush))
                    continue;
                from = to;
            }
            // Jolt limits travel per step. On a rapid reversal the old
            // panel can still cut through the opener's hips. Let it clear
            // before consuming the queued push, or it stops the impulse.
            Vec3 local = door.current.InversedRotationTranslation() * target;
            float gap = local.GetZ() * door.playerPush;
            float next = (target - door.target.GetTranslation()).Dot(door.target.GetAxisZ()) * door.playerPush;
            if (std::abs(local.GetX()) <= door.half.GetX() + radius &&
                gap < door.half.GetZ() + .12f && next > gap + .02f)
                continue;
            normal = from.GetAxisZ() * float(door.playerPush);
            speed = blocked->counterSpeed;
        } else {
            // A sliding gate can travel sideways past Max. Require an
            // outward sweep even if its basis has small rounding errors.
            Vec3 travel = horizontal(to.GetTranslation() - from.GetTranslation());
            float outward = door.playerPush * from.GetAxisZ().Dot(travel);
            if (!(outward > 0 && Square(outward) > .0625f * travel.LengthSq()) ||
                !door_approaching(from, to, door.half, target, radius, seconds, rejected, normal, speed))
                continue;
        }
        float m[12];
        if (std::find(std::begin(h.skel.part), std::end(h.skel.part), -1) != std::end(h.skel.part))
            continue;
        // A door can reach an opponent before his first visible pose.
        // Do not use a previous draw from another room as the point of impact.
        bool drawn = h.count && h.age <= .12f && game_placement(h.skel.top, m) &&
            Square(at[0] - m[9]) + Square(at[2] - m[11]) <= Square(.25f) &&
            std::abs(at[1] - .975f - m[10]) < .35f;
        if (!drawn && !game_door_placement(actor, m))
            continue;
        // Never evict a corpse to process a door.
        if (std::none_of(std::begin(g_doll), std::end(g_doll), [](const Doll& d) { return !d.live; }))
            break;
        if (!spawn_doll(actor, 0, true, true, m))
            continue;
        door.struck[door.hits++] = actor;
        Doll& d = g_doll[find(actor)];
        balance_start(d);
        d.reaction.recover = .48f;
        door_impulse(d, door, from, normal, speed, counter);
        knock_door_hit(actor);
        game_log("door contact %p actor %p pose %s rejected %d counter %d speed %.2f radius %.3f",
                 door.key, actor, drawn ? "drawn" : "controller", rejected, counter, speed, radius);
    }
    if (trace && !candidate)
        game_log("door counter %p opener %p not ready for a physical reaction", door.key, blocked->actor);
}

void sample_doors(float seconds) {
    DoorSample samples[MAX_DOORS];
    int count = game_doors(samples, MAX_DOORS);
    int used = 0;
    g_platformCount = 0;
    for (int i = 0; i < count; ++i) {
        const DoorSample& sample = samples[i];
        Vec3 half(sample.half[0], sample.half[1], sample.half[2]);
        if (!sample.platform)
            half.SetZ(max(half.GetZ(), .035f));
        Mat44 target = load(sample.world);
        if (sample.platform) {
            if (g_platformCount >= MAX_PLATFORMS)
                continue;
            target = Mat44::sRotationTranslation(rotation_of(target), target.GetTranslation());
        }
        int slot = used;
        while (slot < g_doorCount && g_doors[slot].key != sample.key)
            ++slot;
        if (slot == g_doorCount) {
            // Drop unmatched old entries even if all slots were in use.
            if (slot == MAX_DOORS) {
                for (slot = used; slot < MAX_DOORS; ++slot) {
                    int j = i + 1;
                    while (j < count && samples[j].key != g_doors[slot].key)
                        ++j;
                    if (j == count)
                        break;
                }
                if (slot == MAX_DOORS)
                    continue;
                drop_body(g_doors[slot].body);
            } else
                ++g_doorCount;
            g_doors[slot] = Door();
            g_doors[slot].key = sample.key;
            g_doors[slot].platform = sample.platform;
            g_doors[slot].revision = sample.platform ? sample.platform->revision : 0;
            g_doors[slot].current = target;
            g_doors[slot].target = target;
            g_doors[slot].half = half;
        }
        if (slot != used)
            std::swap(g_doors[used], g_doors[slot]);
        Door& door = g_doors[used++];
        // Keep the hit history through recovery and rejected steps. Only
        // the next player opening can take control of this actor again.
        if (door.playerPush != sample.playerPush) {
            door.hits = 0;
            door.reportedBlock = false;
            door.playerPush = sample.playerPush;
        }
        if (sample.platform)
            g_platformSlots[g_platformCount++] = used - 1;
        Mat44 previous = door.target;
        Vec3 change = target.GetTranslation() - previous.GetTranslation();
        door.target = target;
        float travel = (target.GetTranslation() - door.current.GetTranslation()).LengthSq();
        float turn = (target.GetAxisX() - door.current.GetAxisX()).LengthSq();
        if (sample.platform)
            turn = max(turn, (target.GetAxisY() - door.current.GetAxisY()).LengthSq());
        // Replacement, script teleport or a seek after loading a save.
        if (door.platform != sample.platform || (sample.platform && door.revision != sample.platform->revision) ||
            (door.half - half).LengthSq() > .0001f ||
            travel > Square(.40f + seconds * (sample.platform ? 30 : 9)) ||
            turn > Square(.55f + seconds * 10)) {
            drop_body(door.body);
            door.platform = sample.platform;
            door.revision = sample.platform ? sample.platform->revision : 0;
            door.velocity = Vec3::sZero();
            door.half = half;
            door.current = target;
            door.moving = false;
            door.failed = false;
            door.playerPush = 0;
        } else if (door.platform) {
            door.velocity = change / max(seconds, .0001f);
            if (door.velocity.LengthSq() > Square(30.0f))
                door.velocity = Vec3::sZero();
            if (!g_world)
                door.current = target;
        } else if (sample.blocked || change.LengthSq() + (target.GetAxisX() - previous.GetAxisX()).LengthSq() > 1.e-9f) {
            push_opponents(door, previous, seconds, sample.blocked);
            if (!g_world)
                door.current = target;
        }
    }
    while (g_doorCount > used)
        drop_body(g_doors[--g_doorCount].body);
}

int step_doors(int stepsLeft, int moving[MAX_DOORS]) {
    int count = 0;
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < g_doorCount; ++i) {
        Door& door = g_doors[i];
        door.step = Vec3::sZero();
        if (door.failed)
            continue;
        if (door.body.IsInvalid()) {
            RefConst<Shape> shape = door.platform && door.platform->count ?
                platform_shape(*door.platform) : RefConst<Shape>(new BoxShape(door.half, .01f));
            if (!shape) {
                door.failed = true;
                continue;
            }
            BodyCreationSettings settings(shape.GetPtr(),
                door.current.GetTranslation(), rotation_of(door.current), EMotionType::Kinematic, kDoor);
            settings.mUserData = reinterpret_cast<uintptr_t>(door.key);
            if (door.platform) {
                settings.mOverrideMassProperties = EOverrideMassProperties::MassAndInertiaProvided;
                settings.mMassPropertiesOverride.SetMassAndInertiaOfSolidBox(door.half * 2, 1000);
            }
            settings.mFriction = door.platform ? .94f : .52f;
            settings.mRestitution = door.platform ? 0 : .08f;
            door.body = bi.CreateAndAddBody(settings, EActivation::DontActivate);
            if (door.body.IsInvalid())
                continue;
        }
        Vec3 delta = door.target.GetTranslation() - door.current.GetTranslation();
        float turn = (door.target.GetAxisX() - door.current.GetAxisX()).LengthSq();
        if (door.platform) {
            delta += door.velocity * max(0.0f, g_ahead + stepsLeft * kStep);
            turn = max(turn, (door.target.GetAxisY() - door.current.GetAxisY()).LengthSq());
        }
        if (turn + delta.LengthSq() <= 1.e-9f) {
            if (door.moving) {
                bi.DeactivateBody(door.body);
                door.moving = false;
            }
            continue;
        }
        // Spread low-FPS motion over every simulated step. Bound travel
        // at the outer edge too, where a swinging door moves fastest.
        float distance = delta.Length() + Sqrt(turn) * (door.platform ? door.half.Length() : door.half.GetX());
        float t = min(1.0f / stepsLeft, (door.platform ? .50f : .115f) / max(.001f, distance));
        Quat rotation = rotation_of(door.current).SLERP(rotation_of(door.target), t).Normalized();
        Vec3 pos = door.current.GetTranslation() + delta * t;
        bi.MoveKinematic(door.body, pos, rotation, kStep);
        door.step = delta * t;
        door.current = Mat44::sRotationTranslation(rotation, pos);
        door.moving = true;
        if (!door.platform)
            moving[count++] = i;
    }
    return count;
}

// A kinematic leaf can pin an arm through the shoulder. The arm may
// still be moving after the door stops. Keep the guard for half a second
// after actual contact at floor level, never for a lift or a live actor.
void free_pinned_corpse(Doll& d, const int* moving, int count) {
    if (d.down || d.level.IsInvalid() || !d.rider.floor.IsInvalid() || d.lost) {
        d.doorPressSteps = 0;
        return;
    }
    for (int j = 0; j < count; ++j) {
        const Door& door = g_doors[moving[j]];
        Vec3 center = door.current.GetTranslation();
        Vec3 gap = (center - d.last).Abs();
        if (std::abs(center.GetY() - door.half.GetY() - d.ground) > .06f ||
            gap.GetY() > door.half.GetY() + 1.6f ||
            max(gap.GetX(), gap.GetZ()) > door.half.GetX() + door.half.GetZ() + 1.6f)
            continue;
        for (BodyID id : d.body)
            if (!id.IsInvalid() && g_world->WereBodiesInContact(id, door.body)) {
                d.doorPressSteps = 30;
                break;
            }
    }
    if (!d.doorPressSteps)
        return;
    --d.doorPressSteps;
    float depth = 0;
    for (BodyID id : d.body)
        if (!id.IsInvalid())
            depth = max(depth, d.ground - read_part(id)->GetWorldSpaceBounds().mMin.GetY());
    // Leave normal solver overlap and limbs hanging over a drop alone.
    if (depth < .022f || depth > .08f)
        return;
    // Confirm a flat floor at the same height under the pressed parts.
    // The jamb itself or a lower step is not a support plane.
    const TransformedShape level = level_for_cast(d.level);
    for (BodyID id : d.body) {
        if (id.IsInvalid())
            continue;
        const Body& part = *read_part(id);
        if (part.GetWorldSpaceBounds().mMin.GetY() > d.ground - .01f)
            continue;
        Vec3 at = part.GetCenterOfMassPosition();
        at.SetY(d.ground + .10f);
        float fraction;
        Vec3 normal;
        if (first_surface(level, at, Vec3(0, -.2f, 0), fraction, normal) &&
            normal.GetY() > .99f && std::abs(.5f - fraction) < .025f) {
            shift_corpse(d, Vec3(0, min(.020f, depth - .018f), 0));
            return;
        }
    }
}
} // namespace
