/* e2mfc recomputes these two values only while the camera is dirty.
   The caller clears the bit before asking for individual clipping rays. */
static void __fastcall wide_test_validate(unsigned char* camera, void* edx) {
    if (camera[kWideCameraFlags] & kWideCameraDirty) {
        float* lens = (float*)(camera + kWideCameraTanX);
        lens[0] = tanf(*(float*)(camera + 0x110) * 0.5f);
        lens[1] = lens[0] * 0.75f;
    }
}

/* A return in place of each MinHook trampoline lets us exercise the
   actual x87 paths with the same live values as the two game sites. */
__declspec(naked) static void wide_test_return(void) {
    __asm ret
}

__declspec(naked) static void __fastcall wide_test_frusta(float* walk, float* portal) {
    __asm {
        push ebp
        lea ebp, [ecx+0x10]
        fld dword ptr [ecx+4]
        call wide_room_walk_detour
        fstp dword ptr [ecx+4]
        pop ebp
        fld dword ptr [edx]
        fld dword ptr [edx+4]
        call wide_portal_detour
        fstp dword ptr [edx+4]
        fstp dword ptr [edx]
        ret
    }
}

static void wide_camera_test(void) {
    const float aspects[] = { WIDE_NATIVE, 16.0f / 9, 21.0f / 9, WIDE_NATIVE };
    const float angles[] = { 1.31f, 0.21f };
    unsigned char* oldBase = g_base;
    float data[3][0x208 / sizeof(float)] = {0};
    unsigned char* world = (unsigned char*)data[0];
    unsigned char* sky = (unsigned char*)data[1];
    unsigned char* model = (unsigned char*)data[2];
    float* lens = (float*)(world + kWideCameraTanX);
    g_base = image;
    g_wide_validate = wide_test_validate;
    g_wide_room_walk = g_wide_portal = (void*)wide_test_return;
    for (int i = 0; i < 4; ++i) {
        g_wide_aspect = aspects[i];
        wide_camera_bind(world, g_base + kWideWorldFovReturn);
        wide_camera_bind(sky, g_base + kWideSkyFovReturn);
        CHECK(world[kWideCameraFlags] & kWideCameraDirty);
        for (int j = 0; j < 2; ++j) {
            float x = tanf(angles[j] * 0.5f), y = x * 0.75f;
            float walk[] = { x, y }, portal[] = { x, y };
            *(float*)(world + 0x110) = *(float*)(sky + 0x110) = *(float*)(model + 0x110) = angles[j];
            world[kWideCameraFlags] = sky[kWideCameraFlags] = model[kWideCameraFlags] = kWideCameraDirty;
            wide_validate_detour(world, NULL);
            world[kWideCameraFlags] = 0;
            wide_validate_detour(world, NULL);
            wide_validate_detour(sky, NULL);
            wide_validate_detour(model, NULL);
            wide_test_frusta(walk, portal);
            CHECK(fabsf(lens[0] - y * aspects[i]) < 0.00001f && fabsf(lens[1] - y) < 0.00001f);
            CHECK(*(float*)(world + 0x110) == angles[j]);
            CHECK(*(float*)(sky + kWideCameraTanX) == lens[0]);
            CHECK(fabsf(*(float*)(model + kWideCameraTanX) - x) < 0.00001f);
            CHECK(fabsf(walk[0] - lens[0]) < 0.00001f && walk[1] == y && portal[0] == walk[0] && portal[1] == y);
        }
    }
    wide_camera_bind(world, NULL);
    wide_camera_bind(sky, NULL);
    g_wide_validate = NULL;
    g_wide_room_walk = g_wide_portal = NULL;
    g_wide_aspect = WIDE_NATIVE;
    g_base = oldBase;
}
