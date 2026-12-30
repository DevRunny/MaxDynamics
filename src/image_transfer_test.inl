/* No game files needed. Only level-owned, short-lived images may be
   consumed. The caller and both source/destination pointers must match. */
static int test_move_abort, test_move_allowed;
static void* __fastcall test_move_map(void* map, void* edx, const void* first, const void* second) {
    TransferImage* dst = (TransferImage*)((BYTE*)map + 0x2c);
    void* call = g_transfer_e2 + 0x1f776;
    CHECK(!!g_transfer_current == test_move_allowed);
    if (!g_transfer_current) return map;
    CHECK(!image_transfer(dst, first, g_transfer_e2 + 0x1f783));
    CHECK(!image_transfer(dst, first, g_transfer_e2 + 0x1f777));
    CHECK(!image_transfer(dst + 1, first, call));
    CHECK(!image_transfer(dst, second, call));
    dst->live = 1;
    CHECK(!image_transfer(dst, first, call));
    dst->live = 0;
    CHECK(image_transfer(dst, first, call));
    CHECK(!image_transfer(dst, first, call));
    if (test_move_abort) RaiseException(0xe0011100, 0, 0, NULL);
    if (second) CHECK(image_transfer(dst + 1, second, g_transfer_e2 + 0x1f783));
    return map;
}

static void image_transfer_test(void) {
    BYTE map[0xb8] = {0}, color[16], mask[16];
    TransferImage *dst = (TransferImage*)(map + 0x2c);
    TransferImage a = {0}, b;
    BYTE *savedBase = g_base, *savedGr = g_transfer_gr, *savedE2 = g_transfer_e2;
    void* (__fastcall *savedCtor)(void*, void*, const void*, const void*) = image_ctor_orig;
    DWORD wasLoading = g_texture_thread;
    g_base = g_transfer_gr = g_transfer_e2 = image;
    image_ctor_orig = test_move_map;
    image_transfer_reset();
    a.vtable = image + 0x3cbe80;
    a.live = 1;
    a.width = a.height = 2;
    a.pixels = color;
    b = a;
    b.pixels = mask;
    dst[0].vtable = dst[1].vtable = image + 0x1210c;
    g_texture_thread = 0;
    image_transfer_map(map, NULL, &a, NULL, image + 0x1dc4ef);
    g_texture_thread = GetCurrentThreadId();
    image_transfer_map(map, NULL, &a, NULL, image + 0x1dc457);
    image_transfer_map(map, NULL, &a, &b, image + 0x1dc4ef);
    image_transfer_map(map, NULL, &a, &a, image + 0x1dc457);
    a.dds = color;
    image_transfer_map(map, NULL, &a, NULL, image + 0x1dc4ef);
    a.dds = NULL;
    b.bitmap = mask;
    image_transfer_map(map, NULL, &a, &b, image + 0x1dc457);
    b.bitmap = NULL;
    CHECK(!g_transfer_current && !g_transfer_count && a.pixels == color && b.pixels == mask);

    test_move_allowed = test_move_abort = 1;
    __try {
        image_transfer_map(map, NULL, &a, NULL, image + 0x1dc4ef);
        CHECK(0);
    } __except(GetExceptionCode() == 0xe0011100 ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        CHECK(!g_transfer_current && dst->pixels == color && !a.pixels);
    }
    test_move_abort = 0;
    dst->live = 0;
    dst->pixels = NULL;
    dst->width = dst->height = 0;
    a.pixels = color;
    CHECK(image_transfer_map(map, NULL, &a, &b, image + 0x1dc457) == map);
    CHECK(!g_transfer_current && !a.pixels && !b.pixels && dst[0].pixels == color && dst[1].pixels == mask);
    CHECK(dst->live && dst->width == 2 && dst->height == 2 && dst->vtable == image + 0x1210c);
    CHECK(g_transfer_count == 3 && g_transfer_bytes == 48);
    test_move_allowed = 0;
    image_transfer_reset();
    g_texture_thread = wasLoading;
    g_base = savedBase;
    g_transfer_e2 = savedE2;
    g_transfer_gr = savedGr;
    image_ctor_orig = savedCtor;
}
