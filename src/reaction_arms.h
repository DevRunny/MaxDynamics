// Per-character state. Points on the skin stay in the struck body's frame,
// so a turning chest cannot leave the wound behind in level coordinates.
struct ReactionArms {
    int part = -1, hand = -1;
    float severity = 0, age = 0, weight = 0;
    Vec3 point = Vec3::sZero(), normal = Vec3::sZero();
    Vec3 goal = Vec3::sZero(), wrist = Vec3::sZero(); // world skin and wrist targets
    float reach = 0;
    Quat turn[3] = { Quat::sIdentity(), Quat::sIdentity(), Quat::sIdentity() };

    // Close pellets share a wound. Never combine alternating hits on opposite
    // sides of the chest, even though both report the same bone.
    struct Group {
        int part = -1, weapon = -1;
        Vec3 point = Vec3::sZero();
        float remaining = 0, damage = 0;
    } group[4];
};
