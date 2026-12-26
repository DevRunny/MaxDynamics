namespace {
// One shared kinematic body per door. Keep leaf movement independent of
// the private static meshes and the number of characters in the room.
struct Door {
    const void* key = nullptr;
    BodyID body;
    Vec3 half = Vec3::sZero();
    Mat44 current = Mat44::sIdentity(), target = Mat44::sIdentity();
    bool moving = false;
};
Door g_doors[MAX_DOORS];
int g_doorCount;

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
        if (gap.GetY() > door.half.GetY() || max(gap.GetX(), gap.GetZ()) > door.half.GetX() + door.half.GetZ())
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
}

// Measure the sweep at the nearest point of the leaf, not at the hinge.
// A receding panel, a static overlap or a nearby actor behind the jamb
// must not start a reaction.
bool door_approaching(const Door& door, Vec3Arg at) {
    Vec3 local = door.current.InversedRotationTranslation() * at;
    Vec3 edge = Vec3::sMin(door.half, Vec3::sMax(-door.half, local));
    Vec3 p = door.current * edge;
    Vec3 sweep = door.target * edge - p;
    Vec3 way = at - p;
    float closing = way.Dot(sweep);
    if (!(closing > .00001f))
        return false;
    float t = min(1.0f, closing / max(1.e-10f, sweep.LengthSq()));
    return (way - t * sweep).LengthSq() < Square(.245f);
}

void push_opponents(const Door& door) {
    if (!game_reactions_ready())
        return;
    for (auto& h : g_seen) {
        void* actor = h.actor;
        if (!actor || actor == game_player() || h.seen > .12f || find(actor) >= 0)
            continue;
        float at[3], radius;
        if (!game_skeleton_matches(actor, &h.skel) || !game_knock_target(actor, at, &radius) ||
            !door_approaching(door, Vec3(at[0], at[1], at[2])))
            continue;
        float m[12];
        if (!game_placement(h.skel.top, m) || Square(at[0] - m[9]) + Square(at[2] - m[11]) > .64f ||
            std::find(std::begin(h.skel.part), std::end(h.skel.part), -1) != std::end(h.skel.part))
            continue;
        // Never evict a corpse to process a door. The physical contact
        // itself supplies all the momentum, without a bullet or damage.
        if (std::none_of(std::begin(g_doll), std::end(g_doll), [](const Doll& d) { return !d.live; }))
            break;
        if (!spawn_doll(actor, 0, true, true))
            continue;
        Doll& d = g_doll[find(actor)];
        balance_start(d);
        d.reaction.recover = .48f;
        game_log("door contact %p actor %p", door.key, actor);
    }
}

void sample_doors(float seconds) {
    DoorSample samples[MAX_DOORS];
    int count = game_doors(samples, MAX_DOORS);
    int used = 0;
    for (int i = 0; i < count; ++i) {
        const DoorSample& sample = samples[i];
        Vec3 half(sample.half[0], sample.half[1], max(sample.half[2], .035f));
        Mat44 target = load(sample.world);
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
            g_doors[slot].current = target;
            g_doors[slot].half = half;
        }
        if (slot != used)
            std::swap(g_doors[used], g_doors[slot]);
        Door& door = g_doors[used++];
        door.target = target;
        float travel = (target.GetTranslation() - door.current.GetTranslation()).LengthSq();
        float turn = (target.GetAxisX() - door.current.GetAxisX()).LengthSq();
        // Replacement, script teleport or a seek after loading a save.
        if ((door.half - half).LengthSq() > .0001f || travel > Square(.40f + seconds * 9) ||
            turn > Square(.55f + seconds * 10)) {
            drop_body(door.body);
            door.half = half;
            door.current = target;
            door.moving = false;
        } else if (travel + turn > 1.e-9f) {
            push_opponents(door);
            if (!g_world)
                door.current = target;
        }
    }
    while (g_doorCount > used)
        drop_body(g_doors[--g_doorCount].body);
}

void step_doors(int stepsLeft) {
    BodyInterface& bi = g_world->GetBodyInterface();
    for (int i = 0; i < g_doorCount; ++i) {
        Door& door = g_doors[i];
        if (door.body.IsInvalid()) {
            BodyCreationSettings settings(new BoxShape(door.half, .01f),
                door.current.GetTranslation(), rotation_of(door.current), EMotionType::Kinematic, kDoor);
            settings.mFriction = .52f;
            settings.mRestitution = .08f;
            door.body = bi.CreateAndAddBody(settings, EActivation::DontActivate);
            if (door.body.IsInvalid())
                continue;
        }
        Vec3 delta = door.target.GetTranslation() - door.current.GetTranslation();
        float turn = (door.target.GetAxisX() - door.current.GetAxisX()).LengthSq();
        if (turn + delta.LengthSq() <= 1.e-9f) {
            if (door.moving) {
                bi.DeactivateBody(door.body);
                door.moving = false;
            }
            continue;
        }
        // Spread low-FPS motion over every simulated step. Bound travel
        // at the outer edge too, where a swinging door moves fastest.
        float distance = delta.Length() + Sqrt(turn) * door.half.GetX();
        float t = min(1.0f / stepsLeft, .115f / max(.001f, distance));
        Quat rotation = rotation_of(door.current).SLERP(rotation_of(door.target), t).Normalized();
        Vec3 pos = door.current.GetTranslation() + delta * t;
        bi.MoveKinematic(door.body, pos, rotation, kStep);
        door.current = Mat44::sRotationTranslation(rotation, pos);
        door.moving = true;
    }
}
} // namespace
