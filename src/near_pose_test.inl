// Exercise the actual render overlay on the test skeleton, without using
// a projectile or a physics tick to hide a transform left on the model.
float near_pose_draw(const GameSkeleton& s, float weight, float side);
void near_pose_restore(const void* top);
void near_pose_forget();

static void check_near_pose(const wchar_t*) {
    float drift = 0, headTravel = 0, minPass = 1, maxPass = 0;
    Actor a;
    GameSkeleton s;
    for (bool neck : {true, false})
        for (bool aiming : {false, true}) {
            make_actor(a);
            if (aiming) {
                float pos[kNodes][3], world[kNodes][12];
                for (int i = 0; i < kNodes; ++i)
                    memcpy(pos[i], g_template[i].pos, 12);
                for (int arm : {node_index("UpArm-L"), node_index("UpArm-R")}) {
                    pos[arm + 1][1] = 1.31f;
                    pos[arm + 1][2] = .25f;
                    pos[arm + 2][1] = 1.42f;
                    pos[arm + 2][2] = .52f;
                }
                pos[node_index("Gun")][1] = 1.43f;
                pos[node_index("Gun")][2] = .61f;
                skeleton_world(pos, world);
                set_pose(a, world);
            }
            placement_at(neck ? -.8f : 2.3f, 4, kFloor, 9, a.top);
            if (!neck) {
                Node& head = a.node[node_index("Head")];
                mul(a.node[head.parent].local, head.local, head.local);
                head.parent = node_index("Torso");
            }
            game_skeleton(&a, &s);
            if (!neck)
                s.neck = -1;
            Actor original = a;
            float before[kNodes][12];
            for (int i = 0; i < kNodes; ++i)
                world_of(a, i, before[i]);
            int head = s.part[kHead], right = s.part[kUpArmR], left = s.part[kUpArmL];
            // The test skeleton scales one axis by .98. Compare lengths
            // in the frame used by the overlay, before that scale.
            float chestFrame[12], pelvisFrame[12];
            inverse(before[s.part[kTorso]], chestFrame);
            inverse(before[s.part[kPelvis]], pelvisFrame);
            auto span = [](const float frame[12], const float a[12], const float b[12]) {
                float p[3], q[3];
                rooms_point(frame, a + 9, p);
                rooms_point(frame, b + 9, q);
                return dist(p, q);
            };
            V acrossChest = unit({before[right][9] - before[left][9], before[right][10] - before[left][10],
                                  before[right][11] - before[left][11]});
            for (float side : {-1.f, 0.f, 1.f}) {
                float last = 0, lastTravel = 0;
                // Include the range of strengths recorded in the first chapter.
                for (float weight : {.27f, .45f, .64f, 1.f}) {
                    float measured = near_pose_draw(s, weight, side);
                    Actor shown = a;
                    near_pose_draw(s, weight, side);
                    check(!memcmp(a.node, shown.node, sizeof a.node), "repeated passes never stack the flinch");
                    float m[12];
                    for (int node : {node_index("Gun"), s.part[kHandR], s.part[kHandL], s.part[kPelvis]}) {
                        world_of(a, node, m);
                        for (int k = 0; k < 12; ++k)
                            drift = std::max(drift, std::abs(m[k] - before[node][k]));
                    }
                    auto shift = [&](int node) {
                        world_of(a, node, m);
                        return V{m[9] - before[node][9], m[10] - before[node][10], m[11] - before[node][11]};
                    };
                    V move = shift(head);
                    float lean = dot(move, acrossChest);
                    float travel = dist(m + 9, before[head] + 9);
                    check(std::abs(measured - span(pelvisFrame, before[head], m)) < .00001f,
                          "logged travel matches the drawn joint");
                    check(travel > lastTravel && move.y < 0, "the head dips farther as the round gets closer");
                    headTravel = std::max(headTravel, travel);
                    lastTravel = travel;
                    if (side && weight < 1.f) {
                        minPass = std::min(minPass, travel);
                        maxPass = std::max(maxPass, travel);
                        check(travel > (weight < .4f ? .026f : weight < .6f ? .042f : .055f),
                              "ordinary side passes visibly displace the head");
                    }
                    check(side ? lean * side < -last : std::abs(lean) < .001f,
                          "closer rounds turn the head further away, overhead rounds have no lateral bias");
                    last = std::abs(lean);
                    // This skeleton faces down its local negative Y axis.
                    V turn = {before[head][3] - m[3], before[head][4] - m[4], before[head][5] - m[5]};
                    check(turn.y < -.12f && (!side || side * dot(turn, acrossChest) < -.025f),
                          "the chin tucks and the face turns away from the bullet");
                    V r = shift(right), l = shift(left);
                    check(side ? (r.y - l.y) * side > 0 : r.y > 0 && l.y > 0,
                          "the nearer shoulder rises, both rise for an overhead round");
                    if (aiming && side)
                        check((side > 0 ? r.y : l.y) > weight * .044f, "the near shoulder shields the face while aiming");
                    for (int root : {kUpArmL, kUpArmR})
                        for (int joint : {root, root + 1}) {
                            int parent = s.part[joint], child = s.part[joint + 1];
                            float p[12], q[12];
                            world_of(a, parent, p);
                            world_of(a, child, q);
                            float rest = span(chestFrame, before[parent], before[child]);
                            check(std::abs(span(chestFrame, p, q) - rest) < .00001f,
                                  "the shoulder moves without stretching the arm");
                        }
                    near_pose_restore(s.top);
                    check(!memcmp(a.node, original.node, sizeof a.node), "all animated bones restored exactly");
                }
            }
        }
    check(drift < .00001f && headTravel < .086f, "near misses keep the grip and bound head displacement");
    printf("near miss pose: grip error %.8f, side passes %.4f..%.4f m, peak %.4f m\n",
           drift, minPass, maxPass, headTravel);

    Actor b = a, original = a;
    GameSkeleton other;
    game_skeleton(&b, &other);
    near_pose_draw(s, .64f, 1);
    check(near_pose_draw(s, 0, 1) == 0 && !memcmp(a.node, original.node, sizeof a.node),
          "zero weight clears any remaining flinch immediately");
    GameSkeleton missing = s;
    missing.part[kHead] = -1;
    check(near_pose_draw(missing, .64f, 1) == 0 && !memcmp(a.node, original.node, sizeof a.node),
          "an incomplete rig never reports an applied motion");
    near_pose_draw(s, 1, 1);
    near_pose_draw(other, 1, -1);
    near_pose_restore(s.top);
    check(!memcmp(a.node, original.node, sizeof a.node) && memcmp(b.node, original.node, sizeof b.node),
          "removing one opponent does not reset another");
    near_pose_restore(nullptr);
    check(!memcmp(b.node, original.node, sizeof b.node), "a missed removal is repaired before the simulation");
    near_pose_draw(s, 1, 1);
    Node& head = a.node[s.part[kHead]];
    head.local[9] += .005f;
    original.node[s.part[kHead]] = head;
    near_pose_restore(s.top);
    check(!memcmp(a.node, original.node, sizeof a.node), "a new game animation takes precedence");
    near_pose_draw(s, 1, -1);
    Actor shown = a;
    near_pose_forget();
    near_pose_restore(nullptr);
    check(!memcmp(a.node, shown.node, sizeof a.node), "level reset discards stale pointers");
}
