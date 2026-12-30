/* Use the test executable as an existing, read-only archive identity.
   The test reader supplies the bytes, independently of any game files. */
static struct {
    char archive[MAX_PATH];
    const char* path;
    struct { void* name; KfRecord record; } item;
    int calls, loose, longPath;
} kf_fake;

static void __fastcall kf_test_resolve(char* out, const char* path) {
    if (kf_fake.longPath) {
        memset(out, 'X', 300);
        out[300] = 0;
    } else strcpy_s(out, 256, path);
}

static void __fastcall kf_test_physical(char* out, const char* path) {
    sprintf_s(out, 3 * MAX_PATH, "%s%s", kf_fake.archive, kf_fake.loose ? "" : ".missing");
}

static void __fastcall kf_test_search(KfMatch* match, const char* path) {
    match->archive = &kf_fake.path;
    match->entry = &kf_fake.item;
}

static void __fastcall kf_test_read(void* file, void* edx, void* dest, const char* path, unsigned n) {
    CHECK(file == &kf_fake && edx == &kf_fake.item && n == 16);
    memset(dest, ++kf_fake.calls, n);
}

static void kf_cache_test(void) {
    const char* path = "anim\\pose.KF2";
    unsigned char out[16];
    DWORD thread = g_texture_thread;
    KfSearch search = kf_search;
    KfPath resolve = kf_resolve, physical = kf_physical;
    memset(&kf_fake, 0, sizeof kf_fake);
    DWORD len = GetModuleFileNameA(NULL, kf_fake.archive, MAX_PATH);
    CHECK(len && len < MAX_PATH);
    kf_fake.path = kf_fake.archive;
    kf_fake.item.record.size = kf_fake.item.record.packed = sizeof out;
    kf_fake.item.record.method = 3;
    kf_resolve = kf_test_resolve;
    kf_physical = kf_test_physical;
    kf_search = kf_test_search;
    g_texture_thread = GetCurrentThreadId();
    kf_cache_begin(kKfMinFree);
    CHECK(kf_cache_path(path) && !kf_cache_path(NULL) && !kf_cache_path("anim.kf2.txt"));
#define KF_TEST_READ(p) kf_cache_read(kf_test_read, &kf_fake, &kf_fake.item, out, p, sizeof out)
    KF_TEST_READ(path);
    CHECK(g_kf_stats.misses == 1 && g_kf_stats.stored == 1 && out[0] == 1);
    memset(out, 0, sizeof out);
    kf_cache_begin(kKfMinFree);
    KF_TEST_READ(path);
    CHECK(g_kf_stats.hits == 1 && g_kf_stats.hitBytes == 16 && out[0] == 1 && out[15] == 1);
    KfKey key = {0};
    CHECK(kf_cache_source(path, sizeof out, &key) && kf_cache_lookup(&key));
    ++key.source.idLow;
    CHECK(!kf_cache_lookup(&key));
    --key.source.idLow;
    ++key.source.changed;
    CHECK(!kf_cache_lookup(&key));
    KF_TEST_READ("different\\pose.KF2");
    CHECK(g_kf_stats.misses == 1 && out[0] == 2);
    ++kf_fake.item.record.offset;
    KF_TEST_READ(path);
    CHECK(g_kf_stats.misses == 2 && out[0] == 3);
    kf_fake.loose = 1;
    KF_TEST_READ(path);
    CHECK(g_kf_stats.bypass == 1 && !g_kf_source.handle && out[0] == 4);
    kf_fake.loose = 0;
    kf_fake.longPath = 1;
    KF_TEST_READ(path);
    kf_fake.longPath = 0;
    kf_fake.item.record.method = 1;
    KF_TEST_READ(path);
    CHECK(g_kf_stats.bypass == 3 && out[0] == 6);
    kf_fake.item.record.method = 3;
    kf_cache_begin(kKfMinFree - 1);
    KF_TEST_READ(path);
    CHECK(g_kf_stats.lowMemory && !g_kf_cache.bytes && !g_kf_source.handle && out[0] == 7);
    kf_cache_begin(kKfMinFree);
    g_texture_thread = 0;
    KF_TEST_READ(path);
    CHECK(!g_kf_stats.stored && !g_kf_stats.bypass && out[0] == 8);
#undef KF_TEST_READ
    for (unsigned i = 0; i <= kKfSlots; ++i) {
        key.entry.offset = i;
        kf_cache_store(&key, out);
    }
    key.entry.offset = 0;
    CHECK(g_kf_stats.evicted == 1 && !kf_cache_lookup(&key) && g_kf_cache.bytes == kKfSlots * sizeof out);
    kf_cache_begin(0);
    kf_cache_reset();
    kf_resolve = resolve;
    kf_physical = physical;
    kf_search = search;
    g_texture_thread = thread;
}
