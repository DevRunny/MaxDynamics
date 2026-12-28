// A near miss affects the render pass only. Keep the saved transforms per
// model: several opponents can be on the draw list at the same time.
namespace {
struct NearPose {
    struct Bone {
        void* node;
        float original[12], shown[12];
    } bones[7]; // chest, neck, head, two upper arms and two wrists
    int count;

    void set(void* node, Mat44Arg original, Mat44Arg pose) {
        Bone& bone = bones[count++];
        bone.node = node;
        store(original, bone.original);
        store(pose, bone.shown);
        game_write_local(node, bone.shown);
    }
};

// remove runs for scenery too. Scan just the model pointers, and only
// while there are still poses on the draw list.
void* nearTops[kMaxMen];
NearPose nearPoses[kMaxMen];
int nearEnd;

Mat44 near_local(void* node) {
    float m[12];
    game_read_local(node, m);
    return load(m);
}

// Swing the arm around the wrist. The elbow keeps its bend, and the
// inverse turn at the wrist preserves the entire weapon mount, including
// its orientation. An arm already pointing down has less room to shrug.
void near_shrug(NearPose& pose, const GameSkeleton& s, int root, Mat44Arg upper, Mat44Arg undo, Vec3Arg lift) {
    int arm = s.part[root], elbow = s.part[root + 1], hand = s.part[root + 2];
    Mat44 raised = upper;
    if (hand >= 0 && elbow >= 0 && s.parent[hand] == elbow && s.parent[elbow] == arm) {
        Mat44 forearm = upper * near_local(s.node[elbow]);
        Mat44 grip = near_local(s.node[hand]);
        Vec3 pivot = forearm * grip.GetTranslation();
        Vec3 reach = upper.GetTranslation() - pivot;
        if (reach.LengthSq() > Square(.18f) && std::abs(forearm.GetDeterminant3x3()) > .01f) {
            Mat44 swing = Mat44::sRotation(Quat::sFromTo(reach, reach + lift));
            swing.SetTranslation(pivot - swing.Multiply3x3(pivot));
            raised = swing * upper;
            // Some models have a small scale on their local axes.
            Mat44 counter = forearm.Inversed3x3() * swing.Multiply3x3LeftTransposed(forearm);
            Mat44 fixed = counter * grip;
            fixed.SetTranslation(grip.GetTranslation());
            pose.set(s.node[hand], grip, fixed);
        }
    }
    pose.set(s.node[arm], upper, undo * raised);
}
} // namespace

// When a level has been unloaded even the saved node pointers are stale.
void near_pose_forget() {
    nearEnd = 0;
}

void near_pose_restore(const void* top) {
    for (int i = 0; i < nearEnd; ++i) {
        if (!nearTops[i] || (top && nearTops[i] != top))
            continue;
        NearPose& pose = nearPoses[i];
        bool changed = false;
        for (int j = 0; j < pose.count; ++j) {
            const auto& bone = pose.bones[j];
            float current[12];
            game_read_local(bone.node, current);
            // The game can advance its animation before removing the model.
            if (!memcmp(current, bone.shown, sizeof current)) {
                game_write_local(bone.node, bone.original);
                changed = true;
            }
        }
        if (changed)
            game_invalidate(nearTops[i]);
        nearTops[i] = nullptr;
        if (top)
            break;
    }
    while (nearEnd && !nearTops[nearEnd - 1])
        --nearEnd;
}

// Return the travel of the head joint in metres for the draw diagnostics.
float near_pose_draw(const GameSkeleton& s, float weight, float side) {
    if (!s.top)
        return 0;
    near_pose_restore(s.top);
    int chest = s.part[kTorso], head = s.part[kHead], r = s.part[kUpArmR], l = s.part[kUpArmL];
    if (!(weight > 0) || !std::isfinite(weight) || !std::isfinite(side) || chest < 0 || head < 0 || r < 0 || l < 0 ||
        s.parent[r] != chest || s.parent[l] != chest)
        return 0;
    bool neck = s.neck >= 0 && s.parent[head] == s.neck && s.parent[s.neck] == chest;
    if (!neck && s.parent[head] != chest)
        return 0;
    int slot = 0;
    while (slot < nearEnd && nearTops[slot])
        ++slot;
    if (slot == kMaxMen)
        return 0;

    Mat44 armR = near_local(s.node[r]), armL = near_local(s.node[l]);
    Mat44 collar = neck ? near_local(s.node[s.neck]) : Mat44::sIdentity();
    Mat44 skull = near_local(s.node[head]);
    Vec3 before = collar * skull.GetTranslation();
    Vec3 right = armR.GetTranslation() - armL.GetTranslation();
    Vec3 forward = right.Cross(before);
    if (right.LengthSq() < .01f || forward.LengthSq() < .0001f)
        return 0;
    right = right.Normalized();
    forward = forward.Normalized();
    Vec3 up = forward.Cross(right);
    weight = min(weight, 1.0f);
    // Most passes peak well below full strength. Keep a smooth return
    // to the original pose and cap the displacement on the closest pass.
    weight *= 1.54f - .54f * weight;
    side = Clamp(side, -1.0f, 1.0f);
    NearPose& pose = nearPoses[slot];
    pose.count = 0;
    nearTops[slot] = s.top;
    nearEnd = max(nearEnd, slot + 1);

    // Move the silhouette from the chest. Tuck deeper under an overhead
    // round and turn the face away from a pass beside the ear.
    auto turn = [&](float pitch, float roll) {
        return Quat::sRotation(forward, DegreesToRadians(roll * side * weight)) *
               Quat::sRotation(right, DegreesToRadians(pitch * weight));
    };
    Mat44 lean = Mat44::sRotation(turn(6.9f - 1.5f * std::abs(side), 5.75f));
    Mat44 torso = near_local(s.node[chest]);
    pose.set(s.node[chest], torso, torso * lean);
    Quat nod = Quat::sRotation(up, DegreesToRadians(-11.f * side * weight)) * turn(21.f, 9.f);
    Mat44 bent = collar;
    if (neck) {
        Quat split = turn(7.5f, 3.75f);
        Quat frame = rotation_of(collar);
        nod = frame.Conjugated() * split.Conjugated() * nod * frame;
        turn_local(bent, split);
        pose.set(s.node[s.neck], collar, bent);
    }
    Mat44 tucked = skull;
    turn_local(tucked, nod);
    pose.set(s.node[head], skull, tucked);

    Mat44 undo = lean.Transposed3x3();
    Vec3 lift = (up * .055f + forward * .035f) * weight;
    Vec3 shift = right * (-.018f * weight * side);
    near_shrug(pose, s, kUpArmR, armR, undo, shift + lift * (.61f + .39f * side));
    near_shrug(pose, s, kUpArmL, armL, undo, shift + lift * (.61f - .39f * side));
    game_invalidate(s.top);
    Vec3 after = lean * (bent * skull.GetTranslation());
    return torso.Multiply3x3(after - before).Length();
}
