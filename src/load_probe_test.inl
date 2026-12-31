/* Exercise the loading-screen callbacks without launching Max Payne. */
#include "surface_fast_test.inl"
#include "map_fast_test.inl"
#include "map_unload_test.inl"
#include "jpeg_fast_test.inl"
#include "load_screen_fast_test.inl"
#include "image_transfer_test.inl"
#include "kf_cache_test.inl"
static int test_load_starts, test_load_updates, test_load_ends;

static void __cdecl test_load_end(void) { ++test_load_ends; }

static void __fastcall test_load_abort(const void* plan, unsigned char flag) {
    CHECK(texture_active() && g_texture_opening);
    RaiseException(0xe0011104u, 0, 0, NULL);
}

static void __fastcall test_load_begin(const void* plan, unsigned char flag) {
    CHECK(plan == image + 0x46c898 && flag == 1);
    ++test_load_starts;
    load_end(); /* the engine can clean up an old screen here */
}

static void __fastcall test_load_step(const char* label, void* edx, float fraction) {
    CHECK(!strcmp(label, "X_LEVELDB_TI_LOAD") && edx == image && (fraction == .5f || fraction == 1.f));
    ++test_load_updates;
}

static unsigned __fastcall test_load_size(void* file, void* edx, const char* path) {
    return 32;
}

static void* __fastcall test_load_unpack(void* file, void* edx, void* dest, const void* src) {
    memset(dest, 7, 32);
    return dest;
}

static void __fastcall test_load_read(void* file, void* edx, void* dest, const char* path, unsigned n) {
    CHECK(n == 32 && load_unpack(file, edx, dest, image) == dest);
}

static void __fastcall test_load_request(void* mode, void* edx) {
    unsigned char data[32] = {0};
    load_begin(image + 0x46c898, 1);
    CHECK(load_active());
    load_scope_push(data, "outer", 100);
    load_scope_push(image, "inner", 115);
    load_scope_pop(image, 126);
    load_scope_pop(data, 140);
    CHECK(menu_size(NULL, NULL, "test.ldb") == 32);
    menu_read(NULL, NULL, data, "test.LDB", 32);
    CHECK(data[0] == 7 && data[31] == 7);
    load_progress("X_LEVELDB_TI_LOAD", image, .5f);
    menu_read(NULL, NULL, data, "test.ldb", 32);
    load_progress("X_LEVELDB_TI_LOAD", image, 1.f);
    load_end();
}

static void __fastcall test_request_error(void* mode, void* edx) {
    /* A decoder can catch a recoverable error before the request returns. */
    __try {
        RaiseException(0xe0011106u, 0, 0, NULL);
    } __except (GetExceptionCode() == 0xe0011106u ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {}
    RaiseException(0xe0011105u, 0, 0, NULL);
}

static void __fastcall test_object_progress(const char* label, void* edx, float fraction) {}

static EXCEPTION_POINTERS* test_forwarded;
static LONG WINAPI test_prior_filter(EXCEPTION_POINTERS* info) {
    test_forwarded = info;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static LONG WINAPI test_later_filter(EXCEPTION_POINTERS* info) {
    return EXCEPTION_EXECUTE_HANDLER;
}

static void test_crash_log(void) {
    char log[8192] = {0};
    DWORD got;
    EXCEPTION_RECORD fault = {0};
    EXCEPTION_POINTERS info = { &fault, NULL };
    fault.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
    fault.ExceptionAddress = (void*)test_crash_log;
    fault.NumberParameters = 2;
    fault.ExceptionInformation[0] = 1;
    fault.ExceptionInformation[1] = 0x1234;
    CHECK(large_address_flag(NULL) == -1 && large_address_flag(image) == -1);
    CHECK(large_address_flag((const BYTE*)GetModuleHandleW(NULL)) >= 0);
    LPTOP_LEVEL_EXCEPTION_FILTER original = SetUnhandledExceptionFilter(test_prior_filter);
    crash_open(g_log);
    CHECK(!g_crash.output && !g_crash.installed); /* unpinned test host */
    g_crash.pinned = TRUE;
    crash_open(g_log);
    CHECK(g_crash.output && g_crash.previous == test_prior_filter);
    game_graphics("D3D8to9");
    g_load_progress = test_object_progress;
    SetFilePointer(g_log, 0, NULL, FILE_BEGIN);
    SetEndOfFile(g_log);
    load_begin(image + 0x46c898, 1);
    for (int i = 0; i < 302; ++i)
        load_progress("MP_GM_LEVEL_INIT3", image, .5f);
    load_end();
    CHECK(!load_active() && g_crash.count == 302 && !strcmp(g_crash.stage, "MP_GM_LEVEL_INIT3"));
    g_load_request = test_request_error;
    __try {
        load_request(image, NULL);
        CHECK(0);
    } __except (GetExceptionCode() == 0xe0011105u ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {}
    SetLastError(456);
    CHECK(crash_filter(&info) == EXCEPTION_CONTINUE_EXECUTION);
    CHECK(GetLastError() == 456 && test_forwarded == &info);
    CHECK(SetUnhandledExceptionFilter(test_later_filter) == crash_filter);
    crash_close();
    DWORD end = GetFileSize(g_log, NULL);
    test_forwarded = NULL;
    CHECK(crash_filter(&info) == EXCEPTION_CONTINUE_EXECUTION && test_forwarded == &info);
    CHECK(!g_crash.output && GetFileSize(g_log, NULL) == end);
    crash_open(g_log);
    CHECK(g_crash.output && SetUnhandledExceptionFilter(original) == test_later_filter);
    crash_close();
    SetFilePointer(g_log, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(g_log, log, sizeof log - 1, &got, NULL));
    CHECK(strstr(log, "checkpoint=closed last_progress=MP_GM_LEVEL_INIT3 n=302 free_virtual_mib="));
    CHECK(strstr(log, "load request exception") && strstr(log, "code=0xE0011105"));
    const char* report = strstr(log, "unhandled exception");
    CHECK(report && strstr(report, "code=0xC0000005") && strstr(report, "module=weapon_test.exe offset=0x") &&
        strstr(report, "write=0x00001234 graphics=D3D8to9") && strstr(report, "last_progress=MP_GM_LEVEL_INIT3 n=302"));
    CHECK(!strchr(log, '\\') && !strstr(log, "0xE0011106"));
    if (!failed) puts("crash logging, interrupted map, module offsets and filter chaining test ok");
}

static HRESULT WINAPI test_filter(void* texture, const void* palette, UINT level, DWORD filter) {
    CHECK(texture == image && palette == image + 4 && level == 3 && filter == 5);
    return S_FALSE;
}

static int __fastcall test_allocate(void* self, void* edx, void* map, const void* pixels) {
    CHECK(self == image && edx == image + 1 && map == image + 2 && pixels == image + 3);
    CHECK(time_filter(image, image + 4, 3, 5) == S_FALSE);
    return 17;
}

static void __fastcall test_image(void* self, void* edx, int fmt, char* data, int bytes) {
    unsigned wh[2] = {512, 4096};
    CHECK(fmt == 4 && bytes == 123);
    memcpy((unsigned char*)self + 0x19, wh, sizeof wh);
}

static void test_inner_timers(void) {
    InnerGroup* mat = &g_inner.group[innerMaterials];
    InnerGroup* rooms = &g_inner.group[innerRooms];
    InnerGroup* models = &g_inner.group[innerModels];
    InnerTimer parent = inner_start(innerCategory, 10);
    InnerTimer item = inner_start(innerMaterial, 15);
    InnerTimer imageTime = inner_start(inner_format(4), 20);
    inner_stop(imageTime, 50);
    inner_stop(item, 65);
    inner_stop(parent, 90);
    inner_slice("X_LEVELDB_MC_LOAD", 100);
    inner_slice("X_LEVELDB_MC_LOAD", 10);
    CHECK(mat->window == 110 && mat->measured == 80);
    CHECK(mat->costs[innerCategory].self == 30 && mat->costs[innerMaterial].self == 20);
    CHECK(mat->costs[innerJpg].self == 30 && mat->costs[innerCategory].total == 80);
    CHECK(inner_format(5) == innerDds && inner_format(-1) == innerUnknown);
    unsigned char pixels[48] = {0};
    time_image_orig = test_image;
    time_image(pixels, NULL, 4, NULL, 123);
    inner_slice("X_LEVELDB_MC_LOAD", g_inner.pending.measured);
    CHECK(mat->jpgPixels == 512 * 4096 && mat->jpgSizes[3] == 1 && mat->costs[innerJpg].calls == 2);
    /* A non-target slice must never be merged into the next room. */
    inner_stop(inner_start(innerCopy, 100), 108);
    inner_slice("screen.update", 10);
    inner_stop(inner_start(innerLight, 120), 155);
    inner_slice("X_LRRC1", 50);
    CHECK(rooms->window == 50 && rooms->measured == 35 && !rooms->costs[innerCopy].calls);
    load_scope_push(image, "CharacterFactory::getMesh", 170);
    load_scope_push(image + 1, "child", 171);
    inner_stop(inner_start(innerClone, 180), 185);
    load_scope_pop(image + 1, 200);
    load_scope_pop(image, 210);
    CHECK(models->window == 40 && models->measured == 5 && models->costs[innerClone].calls == 1);
    inner_slice("MP_GM_ENEMYINIT", 90);
    time_allocate_orig = test_allocate;
    time_filter_orig = test_filter;
    CHECK(time_allocate(image, image + 1, image + 2, image + 3) == 17);
    inner_slice("X_LRRC1", 100 + g_inner.pending.measured);
    CHECK(rooms->costs[innerAllocate].calls == 1 && rooms->costs[innerFilter].calls == 1);
    CHECK(rooms->costs[innerAllocate].total == rooms->costs[innerAllocate].self + rooms->costs[innerFilter].self);
    CHECK(!g_inner.skipped);
}

static void load_probe_test(const wchar_t* folder, const wchar_t* ini) {
    surface_fast_test();
    map_fast_test();
    map_unload_test();
    if (!failed) puts("parallel rows, opacity, resizing and map unload test ok");
    jpg_fast_test();
    kf_cache_test();
    screen_fast_test();
    image_transfer_test();
    if (!failed) puts("KF2 archive cache, direct JPEG and adaptive loading screen test ok");
    if (!failed) puts("material order, loading screen throttle and texture ownership test ok");
    wchar_t file[MAX_PATH];
    char log[4096] = {0};
    DWORD got = 0;
    int i;
    LONGLONG sum = 0;
    unsigned char* old = g_base;
    LoadTrace* t = &g_load_trace;
    if (!GetTempFileNameW(folder, L"mdl", 0, file)) {
        CHECK(0);
        return;
    }
    g_log = CreateFileW(file, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    CHECK(g_log != INVALID_HANDLE_VALUE);
    if (g_log == INVALID_HANDLE_VALUE) return;
    g_base = image;
    QueryPerformanceFrequency(&g_qpc_freq);
    g_load_begin = test_load_begin;
    g_load_progress = test_load_step;
    g_load_end = test_load_end;
    g_load_request = test_load_request;
    g_menu_size = test_load_size;
    g_menu_read = test_load_read;
    g_load_unpack = test_load_unpack;
    CHECK(!strcmp(load_kind(image + 0x46c488), "map"));
    CHECK(!strcmp(load_kind(image + 0x46c690), "same-map-save"));
    CHECK(!load_kind(image + 0x46caa0));
    CHECK(WritePrivateProfileStringW(L"Log", L"Enabled", L"0", ini));
    config_load(ini);
    load_begin(image + 0x46c898, 1);
    CHECK(!load_active() && !g_load_serial && texture_active());
    CHECK(WritePrivateProfileStringW(L"Log", L"Enabled", L"1", ini));
    config_load(ini);
    *(int*)(image + 0xb4) = 2;
    load_request(image, NULL);
    CHECK(!load_active() && !texture_active() && g_load_serial == 1 && test_load_starts == 2 && test_load_ends == 3 && test_load_updates == 2);
    CHECK(t->sizes.count == 1 && t->reads.count == 2 && t->unpack.count == 2);
    CHECK(t->files[0].count == 2 && t->files[0].nested == 64 && !strcmp(t->files[0].name, "ldb"));
    CHECK(t->profile[0].total == 40 && t->profile[0].nested == 11 && t->profile[1].total == 11 && !t->depth);
    CHECK(t->stage[1].count == 2 && t->stage[1].nested == t->reads.total);
    for (i = 0; i < kLoadRows; ++i) sum += t->stage[i].total;
    CHECK(sum == t->last - t->start);
    SetFilePointer(g_log, 0, NULL, FILE_BEGIN);
    CHECK(ReadFile(g_log, log, sizeof log - 1, &got, NULL));
    CHECK(strstr(log, "map+save closed screen_ms=") && strstr(log, "stage X_LEVELDB_TI_LOAD") &&
        strstr(log, "requested_bytes=64") && strstr(log, "before_screen_ms=") && !strstr(log, "test.LDB"));
    load_begin(image + 0x46c898, 1);
    CHECK(t->serial == 2 && !t->depth && !t->reads.count && !t->unpack.count);
    test_inner_timers();
    CHECK(!strcmp(load_file_type("no_extension")->name, "unknown"));
    for (i = 0; i < kLoadDepth + 1; ++i)
        load_scope_push(image + i, "recursive", 10 + i);
    for (i = kLoadDepth; i >= 0; --i)
        load_scope_pop(image + i, 120 - i);
    CHECK(!t->depth && t->truncated == 1 && load_row(t->profile, kLoadRows, "recursive")->count == kLoadDepth);
    load_end();
    CHECK(!load_active());
    CHECK(time_allocate(image, image + 1, image + 2, image + 3) == 17 && !g_inner.dirty);
    load_begin(image + 0x46c898, 1);
    CHECK(!g_inner.group[innerModels].window && !g_inner.group[innerMaterials].measured);
    load_end();
    /* A failed open must unwind our per-load state without swallowing
       the engine's exception. Verify the following map starts cleanly. */
    g_load_begin = test_load_abort;
    __try {
        load_begin(image + 0x46c898, 1);
        CHECK(0);
    } __except (GetExceptionCode() == 0xe0011104u ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        CHECK(!texture_active() && !g_texture_opening && !load_active());
        CHECK(!g_surface_pool.work && !g_jpg.reserved && !g_jpg.compressed);
    }
    g_load_begin = test_load_begin;
    load_begin(image + 0x46c898, 1);
    CHECK(texture_active() && load_active() && !g_screen_fast.drawn && !g_screen_fast.skipped);
    load_end();
    CHECK(!load_active() && !texture_active());
    if (!failed) puts("map load cancellation and recovery test ok");
    test_crash_log();
    CloseHandle(g_log);
    g_log = INVALID_HANDLE_VALUE;
    g_base = old;
    if (!failed) puts("load details: per-stage self time, x86 forwarding and reset test ok");
    if (!failed) puts("loading screen, nested scopes and buffered resource timing test ok");
}
