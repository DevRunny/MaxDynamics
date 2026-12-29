/* The world camera, the room walk and each portal all compute their own
   half-angle tangents using a virtual 640 x 480 viewport. Widen X only
   after Y has been calculated. The original angle remains available to
   the game's zoom, scripted cameras and saved games. */
static float wide_comic_camera_scale(void* camera);

enum {
    kWideWorldFovReturn = 0x2777C8,
    kWideSkyFovReturn = 0x2DA4B8,
    kWideCameraFlags = 0xE0,
    kWideCameraDirty = 0x40,
    kWideCameraTanX = 0x200
};

typedef void (__fastcall *WideSetFovFn)(unsigned char*, void*, float);
typedef void (__fastcall *WideValidateFn)(unsigned char*, void*);
static WideSetFovFn g_wide_set_fov;
static WideValidateFn g_wide_validate;
static void* g_wide_room_walk;
static void* g_wide_portal;
static unsigned char* g_wide_world_camera;
static unsigned char* g_wide_sky_camera;
static float g_wide_world_scale = 1.0f;
static float g_wide_sky_scale = 1.0f;

/* The second camera copies the first one's angle to draw the background.
   The comic and the weapon preview also call setFOV. Keep those separate. */
static void wide_camera_bind(unsigned char* camera, const void* caller) {
    int world = caller == g_base + kWideWorldFovReturn;
    int sky = caller == g_base + kWideSkyFovReturn;
    if (!world && camera == g_wide_world_camera) {
        g_wide_world_camera = NULL;
        camera[kWideCameraFlags] |= kWideCameraDirty;
    }
    if (!sky && camera == g_wide_sky_camera) {
        g_wide_sky_camera = NULL;
        camera[kWideCameraFlags] |= kWideCameraDirty;
    }
    if (world || sky) {
        unsigned char** current = world ? &g_wide_world_camera : &g_wide_sky_camera;
        float* scale = world ? &g_wide_world_scale : &g_wide_sky_scale;
        float next = wide_aspect() * 0.75f;
        if (*current != camera || *scale != next)
            camera[kWideCameraFlags] |= kWideCameraDirty;
        *current = camera;
        *scale = next;
    }
}

static void __fastcall wide_set_fov_detour(unsigned char* camera, void* edx, float fov) {
    g_wide_set_fov(camera, edx, fov);
    wide_camera_bind(camera, _ReturnAddress());
}

static void __fastcall wide_validate_detour(unsigned char* camera, void* edx) {
    int dirty = camera[kWideCameraFlags] & kWideCameraDirty;
    g_wide_validate(camera, edx);
    /* prepare() calls validate() again for individual clipping rays.
       On clean calls the original leaves the cached tangents untouched. */
    if (dirty) {
        float scale = camera == g_wide_world_camera ? g_wide_world_scale :
                      camera == g_wide_sky_camera ? g_wide_sky_scale :
                      wide_comic_camera_scale(camera);
        if (scale != 1.0f) {
            float x;
            memcpy(&x, camera + kWideCameraTanX, sizeof x);
            x *= scale;
            memcpy(camera + kWideCameraTanX, &x, sizeof x);
        }
    }
}

/* Room walk: Y is live in ST(0). Both left and right bounds use this
   local X. The trampoline reloads it and negates it for the left edge. */
__declspec(naked) static void wide_room_walk_detour(void) {
    __asm {
        fld dword ptr [ebp-0x10]
        fmul dword ptr [g_wide_world_scale]
        fstp dword ptr [ebp-0x10]
        jmp dword ptr [g_wide_room_walk]
    }
}

/* Portal subviewport: ST(0) = Y, ST(1) = X. Preserve the x87 stack. */
__declspec(naked) static void wide_portal_detour(void) {
    __asm {
        fxch st(1)
        fmul dword ptr [g_wide_world_scale]
        fxch st(1)
        jmp dword ptr [g_wide_portal]
    }
}

static int wide_camera_install(void) {
    static const unsigned char worldCall[] = {
        0x8B, 0x97, 0xD0, 0x05, 0, 0, 0x52, 0x8B, 0xCE, 0xFF, 0x15, 0xA8, 0xA5, 0x7C, 0
    };
    static const unsigned char skyCall[] = {
        0x8B, 0x4E, 0x04, 0xD9, 0x1C, 0x24, 0xFF, 0x15, 0xA8, 0xA5, 0x7C, 0
    };
    static const unsigned char walkSig[] = {
        0xDE, 0xF9, 0xD9, 0x55, 0xEC, 0xD9, 0x45, 0xF0, 0xD9, 0xE0, 0xD9, 0x15, 0x10, 0x46, 0x8B, 0
    };
    static const unsigned char portalSig[] = {
        0xDE, 0xF9, 0x74, 0x11, 0x66, 0x09, 0x8F, 0xE0, 0, 0, 0, 0xC7, 0x87, 0x74, 4, 0, 0, 0, 0, 0, 0,
        0x8A, 0x97, 0x78, 4, 0, 0, 0xB0, 1
    };
    static const unsigned char validateSig[] = {
        0x8A, 0x81, 0xE0, 0, 0, 0, 0xC0, 0xE8, 6, 0xA8, 1, 0x74, 0x3A, 0xD9, 0x81, 0x10, 1, 0, 0
    };
    HMODULE e2 = GetModuleHandleA("e2mfc.dll");
    unsigned char got[sizeof validateSig];
    void* validate = e2 ? (void*)GetProcAddress(e2, "?validate@P_Camera@@QAEXXZ") : NULL;
    void* setFov = e2 ? (void*)GetProcAddress(e2, "?setFOV@P_Camera@@QAEXM@Z") : NULL;
    if (!setFov || !validate || !rd(validate, got, sizeof got) || memcmp(got, validateSig, sizeof got) ||
        !find_sig(kWideWorldFovReturn - sizeof worldCall, worldCall, sizeof worldCall) ||
        !find_sig(kWideSkyFovReturn - sizeof skyCall, skyCall, sizeof skyCall) ||
        !find_sig(0x27A143, walkSig, sizeof walkSig) || !find_sig(0x27AEC6, portalSig, sizeof portalSig))
        return 0;

    /* Enable camera tracking last. Until then both frustum hooks use 1. */
    return install_hook(g_base + 0x27A148, (void*)wide_room_walk_detour, &g_wide_room_walk) &&
           install_hook(g_base + 0x27AEDB, (void*)wide_portal_detour, &g_wide_portal) &&
           install_hook(validate, (void*)wide_validate_detour, (void**)&g_wide_validate) &&
           install_hook(setFov, (void*)wide_set_fov_detour, (void**)&g_wide_set_fov);
}
