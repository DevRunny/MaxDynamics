/* Only cache complete KF2 reads on the map loading thread. Each entry
   owns a byte copy. Animation objects, R_File records and destination
   buffers are owned by the engine and never survive a call here. */
enum { kKfSlots = 640, kKfBudget = 16 << 20, kKfLimit = 1 << 20, kKfMinFree = 128 << 20 };
typedef void (__fastcall *KfRead)(void*, void*, void*, const char*, unsigned);
typedef void (__fastcall *KfPath)(char*, const char*);

/* R_File::searchFile returns three pointers. The first field of the
   selected archive is the path R_File::load uses for its second fopen. */
typedef struct {
    const char* const* archive;
    const void* entry;
    const void* directory;
} KfMatch;
typedef void (__fastcall *KfSearch)(KfMatch*, const char*);
static KfPath kf_resolve, kf_physical;
static KfSearch kf_search;

typedef struct {
    unsigned size, offset, packed, flags, directory, seed, method;
} KfRecord;

typedef struct {
    DWORD volume, idHigh, idLow, sizeHigh, sizeLow;
    LONGLONG changed, written;
} KfIdentity;

typedef struct {
    KfIdentity source;
    KfRecord entry;
    char path[256];
} KfKey;

typedef struct {
    KfKey key;
    unsigned char* data;
    ULONGLONG age;
} KfSlot;

static struct {
    KfSlot slots[kKfSlots];
    unsigned bytes;
    ULONGLONG age;
} g_kf_cache;
static struct {
    HANDLE handle;
    KfIdentity id;
    char archive[MAX_PATH];
} g_kf_source;
static struct {
    unsigned hits, misses, bypass, evicted, stored, hitBytes, lowMemory;
    LONGLONG hitTicks, missTicks, bypassTicks;
} g_kf_stats;

static void kf_cache_close(void) {
    if (g_kf_source.handle) {
        CloseHandle(g_kf_source.handle);
        g_kf_source.handle = NULL;
    }
}

static void kf_cache_begin(ULONGLONG available) {
    kf_cache_close();
    memset(&g_kf_stats, 0, sizeof g_kf_stats);
    if (available < kKfMinFree) {
        g_kf_stats.lowMemory = 1;
        for (unsigned i = 0; i < kKfSlots; ++i) free(g_kf_cache.slots[i].data);
        memset(&g_kf_cache, 0, sizeof g_kf_cache);
    }
}

static void kf_cache_reset(void) {
    MEMORYSTATUSEX m = {sizeof m};
    kf_cache_begin(GlobalMemoryStatusEx(&m) ? m.ullAvailVirtual : 0);
}

static void kf_cache_report(void) {
    game_log("load #%u KF2 hits=%u hit_ms=%.2f hit_bytes=%u misses=%u miss_ms=%.2f bypass=%u bypass_ms=%.2f stored=%u evicted=%u cache_bytes=%u low_memory=%u",
        g_load_trace.serial, g_kf_stats.hits, load_ms(g_kf_stats.hitTicks), g_kf_stats.hitBytes,
        g_kf_stats.misses, load_ms(g_kf_stats.missTicks), g_kf_stats.bypass, load_ms(g_kf_stats.bypassTicks),
        g_kf_stats.stored, g_kf_stats.evicted, g_kf_cache.bytes, g_kf_stats.lowMemory);
}

static void kf_cache_install(HMODULE rl) {
    /* Verify 1.05's search result and offsets before using its archive index. */
    static const unsigned char result[] = {0x8b,0x45,0xe8,0x8b,0x4d,0xdc,0x8b,0x55,0xd8,0x89,0x31,0x5f,0x89,0x51,4,0x89,0x41,8};
    static const unsigned char offset[] = {0x8b,0x45,0xd4,0x8b,0x48,8,0x53,0x51,0x57};
    if (!rl || !inner_entry(rl, 0x101e6, result, sizeof result) || !inner_entry(rl, 0x11f45, offset, sizeof offset))
        return;
    kf_resolve = (KfPath)GetProcAddress(rl, "?relativeToAbsolutePath@R_File@@CIXPADPBD@Z");
    kf_physical = (KfPath)GetProcAddress(rl, "?absolutePathToDirStructure@R_File@@CIXPADPBD@Z");
    if (kf_resolve && kf_physical)
        kf_search = (KfSearch)GetProcAddress(rl, "?searchFile@R_File@@CIXPAUR_RASFind@1@PBD@Z");
    game_log("load KF2 cache ready=%d limit=%u", kf_search != NULL, kKfBudget);
}

/* One read-only handle keeps the selected archive stable during a map
   load. Release it on a source switch, native exception or screen close.
   At the next load, check identity even for a same-size replacement. */
static int kf_cache_archive(const char* archive) {
    if (g_kf_source.handle && !strcmp(g_kf_source.archive, archive)) return 1;
    kf_cache_close();
    if (!archive[0] || archive[1] != ':' || archive[2] != '\\' || strnlen(archive, MAX_PATH) == MAX_PATH)
        return 0;
    HANDLE h = CreateFileA(archive, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    FILE_BASIC_INFO basic;
    if (!GetFileInformationByHandle(h, &info) ||
        !GetFileInformationByHandleEx(h, FileBasicInfo, &basic, sizeof basic) ||
        !(info.nFileIndexLow | info.nFileIndexHigh) || !basic.ChangeTime.QuadPart) {
        CloseHandle(h);
        return 0;
    }
    strcpy_s(g_kf_source.archive, sizeof g_kf_source.archive, archive);
    g_kf_source.id.volume = info.dwVolumeSerialNumber;
    g_kf_source.id.idHigh = info.nFileIndexHigh;
    g_kf_source.id.idLow = info.nFileIndexLow;
    g_kf_source.id.sizeHigh = info.nFileSizeHigh;
    g_kf_source.id.sizeLow = info.nFileSizeLow;
    g_kf_source.id.changed = basic.ChangeTime.QuadPart;
    g_kf_source.id.written = basic.LastWriteTime.QuadPart;
    g_kf_source.handle = h;
    return 1;
}

/* Repeat the game's lookup on each read. A loose file takes precedence.
   Never assume the current root, working directory or active mod stayed
   the same. Leave compressed entries and ambiguous paths to the game. */
static int kf_cache_source(const char* path, unsigned n, KfKey* key) {
    char resolved[2 * MAX_PATH] = {0}, physical[3 * MAX_PATH] = {0};
    KfMatch match = {0};
    const char* archive;
    kf_resolve(resolved, path);
    size_t len = strnlen(resolved, sizeof key->path);
    if (!len || len == sizeof key->path) return 0;
    memcpy(key->path, resolved, len + 1);
    kf_physical(physical, resolved);
    if (!physical[0] || strnlen(physical, MAX_PATH) == MAX_PATH ||
        GetFileAttributesA(physical) != INVALID_FILE_ATTRIBUTES) return 0;
    DWORD error = GetLastError();
    if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return 0;
    kf_search(&match, resolved);
    if (!match.archive || !match.entry || !rd(match.archive, &archive, sizeof archive) || !archive ||
        !rd((const unsigned char*)match.entry + 4, &key->entry, sizeof key->entry) ||
        key->entry.method != 3 || key->entry.size != n || key->entry.packed != n ||
        !kf_cache_archive(archive)) return 0;
    key->source = g_kf_source.id;
    return key->source.sizeHigh || (key->entry.offset <= key->source.sizeLow && n <= key->source.sizeLow - key->entry.offset);
}

static KfSlot* kf_cache_lookup(const KfKey* key) {
    for (unsigned i = 0; i < kKfSlots; ++i) {
        KfSlot* s = g_kf_cache.slots + i;
        if (s->data && s->key.entry.offset == key->entry.offset && !memcmp(&s->key, key, sizeof *key)) {
            s->age = ++g_kf_cache.age;
            return s;
        }
    }
    return NULL;
}

static void kf_cache_store(const KfKey* key, const void* data) {
    unsigned n = key->entry.size;
    if (!n || n > kKfLimit) return;
    KfSlot* slot = NULL;
    while (!slot || g_kf_cache.bytes > kKfBudget - n) {
        KfSlot* oldest = NULL;
        for (unsigned i = 0; i < kKfSlots; ++i) {
            KfSlot* s = g_kf_cache.slots + i;
            if (!s->data) slot = s;
            else if (!oldest || s->age < oldest->age) oldest = s;
        }
        if (slot && g_kf_cache.bytes <= kKfBudget - n) break;
        if (!oldest) return;
        slot = oldest;
        free(slot->data);
        slot->data = NULL;
        g_kf_cache.bytes -= slot->key.entry.size;
        ++g_kf_stats.evicted;
    }
    slot->data = (unsigned char*)malloc(n);
    if (!slot->data) return;
    memcpy(slot->data, data, n);
    slot->key = *key;
    slot->age = ++g_kf_cache.age;
    g_kf_cache.bytes += n;
    ++g_kf_stats.stored;
}

static int kf_cache_path(const char* path) {
    if (!path) return 0;
    size_t len = strnlen(path, 256);
    return len > 4 && len < 256 && !_stricmp(path + len - 4, ".kf2");
}

static void kf_cache_read(KfRead readFile, void* file, void* edx, void* dest, const char* path, unsigned n) {
    if (!texture_active() || !kf_cache_path(path)) {
        readFile(file, edx, dest, path, n);
        return;
    }
    LONGLONG start = load_ticks();
    KfKey key = {0};
    if (g_kf_stats.lowMemory || !kf_search || !file || !dest || !n || n > kKfLimit || !kf_cache_source(path, n, &key)) {
        kf_cache_close();
        readFile(file, edx, dest, path, n);
        ++g_kf_stats.bypass;
        g_kf_stats.bypassTicks += load_ticks() - start;
        return;
    }
    KfSlot* hit = kf_cache_lookup(&key);
    __try {
        if (hit) memcpy(dest, hit->data, n);
        else {
            readFile(file, edx, dest, path, n);
            kf_cache_store(&key, dest);
        }
    } __finally {
        if (AbnormalTermination()) kf_cache_close();
    }
    if (hit) {
        ++g_kf_stats.hits;
        g_kf_stats.hitBytes += n;
        g_kf_stats.hitTicks += load_ticks() - start;
    } else {
        ++g_kf_stats.misses;
        g_kf_stats.missTicks += load_ticks() - start;
    }
}
