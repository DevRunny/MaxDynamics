/* Max Payne skeleton bone names. These are the game's node names. */
#ifndef MAXDYNAMICS_BONES_H
#define MAXDYNAMICS_BONES_H

#define RAGDOLL_PARTS 15

enum Part {
    kPelvis, kTorso, kHead,
    kUpArmR, kLoArmR, kHandR,
    kUpArmL, kLoArmL, kHandL,
    kUpLegR, kLoLegR, kFootR,
    kUpLegL, kLoLegL, kFootL
};

static const char* const kBoneName[RAGDOLL_PARTS] = {
    "Pelvis",
    "Torso",
    "Head",
    "UpArm-R", "LoArm-R", "Hand-R",
    "UpArm-L", "LoArm-L", "Hand-L",
    "UpLeg-R", "LoLeg-R", "Foot-R",
    "UpLeg-L", "LoLeg-L", "Foot-L"
};

/* Parent part. The pelvis has none. */
static const int kBoneParent[RAGDOLL_PARTS] = {
    -1,
    0,
    1,
    1, 3, 4,
    1, 6, 7,
    0, 9, 10,
    0, 12, 13
};

#endif
