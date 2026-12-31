/* Max Payne 1.05. Observe the loading screen without enabling engine
   profiling, changing its progress values or doing log I/O per resource.
   A progress call reports work ALREADY done. Charge time up to that call
   to its label, and time inside the original callback to screen.update. */
typedef void (__fastcall *LoadBeginFn)(const void* plan, unsigned char flag);
typedef void (__fastcall *LoadProgressFn)(const char* label, void* edx, float fraction);
typedef void (__cdecl *LoadEndFn)(void);
typedef void* (__fastcall *LoadUnpackFn)(void*, void*, void*, const void*);
typedef void* (__fastcall *LoadProfileFn)(void*, void*, const char*);
static LoadBeginFn g_load_begin;
static LoadProgressFn g_load_progress;
static LoadEndFn g_load_end;
static ThisFn g_load_request;
static LoadUnpackFn g_load_unpack;
static LoadProfileFn g_load_profile;
static ThisFn g_load_profile_end;

typedef struct {
    char name[56];
    unsigned count;
    LONGLONG total, peak;
    LONGLONG nested; /* stage read ticks, child scope ticks, or requested file bytes */
} LoadRow;

enum { kLoadRows = 80, kLoadDepth = 48, kLoadExtensions = 24 };
typedef struct {
    const void* key;
    LoadRow* row;
    LONGLONG start, children;
    int inMesh;
} LoadScope;

typedef struct {
    const char* kind;
    unsigned serial;
    LONGLONG start, last, cpu, present, lastRead;
    IO_COUNTERS io;
    int haveIO, busy, depth, truncated, lost;
    LoadRow stage[kLoadRows], profile[kLoadRows], files[kLoadExtensions];
    LoadRow reads, sizes, unpack;
    LoadScope stack[kLoadDepth];
} LoadTrace;

static LoadTrace g_load_trace;
static volatile DWORD g_load_thread;
static unsigned g_load_serial;

static int load_active(void) {
    return g_load_thread && g_load_thread == GetCurrentThreadId();
}

static LONGLONG load_ticks(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

static double load_ms(LONGLONG delta) {
    return 1000.0 * (double)delta / g_qpc_freq.QuadPart;
}

static LONGLONG load_cpu(void) {
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user))
        return -1;
    return (((LONGLONG)kernel.dwHighDateTime + user.dwHighDateTime) << 32)
        + kernel.dwLowDateTime + user.dwLowDateTime;
}

/* Copy labels. A script may supply a temporary string. Reserve one bucket
   for overflow, so even an unusual mod cannot grow the trace indefinitely. */
static LoadRow* load_row(LoadRow* rows, int capacity, const char* name) {
    int i;
    /* A disabled R_Profile need not touch its argument. Only inspect it
       inside the guard, and keep a bounded, printable copy. */
    char copy[sizeof rows[0].name];
    __try {
        for (i = 0; name && i < (int)sizeof copy - 1; ++i) {
            char c = name[i];
            if (c < 32 || c > 126) break;
            copy[i] = c;
        }
        copy[i] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        copy[0] = 0;
    }
    if (!copy[0]) strcpy_s(copy, sizeof copy, "unknown");
    for (i = 0; i < capacity - 1; ++i) {
        if (!rows[i].name[0]) {
            strcpy_s(rows[i].name, sizeof rows[i].name, copy);
            return rows + i;
        }
        if (!strcmp(rows[i].name, copy))
            return rows + i;
    }
    strcpy_s(rows[i].name, sizeof rows[i].name, "other");
    return rows + i;
}

static void load_add(LoadRow* row, LONGLONG elapsed, LONGLONG nested) {
    ++row->count;
    row->total += elapsed;
    row->nested += nested;
    if (elapsed > row->peak) row->peak = elapsed;
}

#include "load_detail.inl"
#include "kf_cache.inl"
#include "load_screen_fast.inl"

static void texture_close(void) {
    if (!texture_active() || g_texture_opening) return;
    kf_cache_close();
    surface_workers_stop();
    jpg_queue_stop();
    g_texture_thread = 0;
}

/* Texture processing is independent of diagnostic logging. Do not start
   a pool for startup, saving, or reloading a save on the current map. */
static void texture_open(const void* plan, unsigned char flag) {
    if (g_texture_thread || (plan != g_base + 0x46c488 && plan != g_base + 0x46c898)) {
        g_load_begin(plan, flag);
        return;
    }
    memset(&g_jpg, 0, sizeof g_jpg);
    surface_reset();
    kf_cache_reset();
    map_fast_reset();
    map_unload_reset();
    screen_fast_reset();
    image_transfer_reset();
    g_texture_thread = GetCurrentThreadId();
    g_texture_opening = 1;
    __try {
        g_load_begin(plan, flag);
        if (jpg_import_orig && jpg_load_orig) jpg_queue_start();
    } __finally {
        g_texture_opening = 0;
        if (AbnormalTermination()) {
            texture_close();
            if (load_active()) g_load_thread = 0;
        }
    }
}

static LoadRow* load_slice(const char* label, LONGLONG now) {
    LoadTrace* t = &g_load_trace;
    LoadRow* row = load_row(t->stage, kLoadRows, label);
    inner_slice(row->name, now - t->last);
    load_add(row, now - t->last, t->reads.total - t->lastRead);
    t->lastRead = t->reads.total;
    t->last = now;
    return row;
}

/* Preserve the last real engine progress call across screen.close and the
   profiler's synthetic tail. A closed screen can also mean an aborted load. */
static void load_checkpoint(const char* event) {
    MEMORYSTATUSEX m = {sizeof m};
    int available = GlobalMemoryStatusEx(&m) ? (int)(m.ullAvailVirtual >> 20) : -1;
    game_log("load #%u %s checkpoint=%s last_progress=%s n=%u free_virtual_mib=%d",
        g_load_trace.serial, g_load_trace.kind, event, g_crash.stage, g_crash.count, available);
}

/* R_File::load is the buffered reader already hooked for the options menu.
   Track requested bytes, not physical disk bytes. Do not retain file paths. */
static LoadRow* load_file_type(const char* path) {
    const char* ext = path ? strrchr(path, '.') : NULL;
    char key[10] = {0};
    int i = 0;
    if (ext) {
        for (++ext; *ext && i < (int)sizeof key - 1; ++ext) {
            char c = *ext;
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if ((c < 'a' || c > 'z') && (c < '0' || c > '9')) break;
            key[i++] = c;
        }
    }
    if (!ext || *ext || !i) strcpy_s(key, sizeof key, "unknown");
    return load_row(g_load_trace.files, kLoadExtensions, key);
}

static void* __fastcall load_unpack(void* file, void* edx, void* out, const void* data) {
    if (!load_active()) return g_load_unpack(file, edx, out, data);
    LONGLONG start = load_ticks();
    void* result = g_load_unpack(file, edx, out, data);
    load_add(&g_load_trace.unpack, load_ticks() - start, 0);
    return result;
}

/* R_Profile instances can nest even when the game's own profiler is off.
   Match the destructor to its instance; scopes spanning a screen boundary
   have no matching constructor/destructor within this measurement. */
static void load_scope_push(void* key, const char* name, LONGLONG now) {
    LoadTrace* t = &g_load_trace;
    if (t->depth == kLoadDepth) {
        ++t->truncated;
        return;
    }
    LoadScope* s = &t->stack[t->depth++];
    s->key = key;
    s->row = load_row(t->profile, kLoadRows, name);
    s->inMesh = (t->depth > 1 && t->stack[t->depth - 2].inMesh) ||
        !strcmp(s->row->name, "CharacterFactory::getMesh");
    s->start = now;
    s->children = 0;
}

static void load_scope_pop(void* key, LONGLONG now) {
    LoadTrace* t = &g_load_trace;
    int i = t->depth;
    while (i && t->stack[i - 1].key != key) --i;
    if (!i) return;
    t->lost += t->depth - i;
    t->depth = i - 1;
    LoadScope* s = &t->stack[t->depth];
    LONGLONG dt = now - s->start;
    if (s->inMesh && (!t->depth || !t->stack[t->depth - 1].inMesh))
        g_inner.group[innerModels].window += dt;
    load_add(s->row, dt, s->children);
    if (t->depth) t->stack[t->depth - 1].children += dt;
}

static void* __fastcall load_profile(void* self, void* edx, const char* name) {
    void* result = g_load_profile(self, edx, name);
    if (load_active()) load_scope_push(self, name, load_ticks());
    return result;
}

static void __fastcall load_profile_end(void* self, void* edx) {
    if (load_active()) load_scope_pop(self, load_ticks());
    g_load_profile_end(self, edx);
}

static void load_report(const char* status, LONGLONG end) {
    LoadTrace* t = &g_load_trace;
    IO_COUNTERS io;
    LONGLONG present = stats_present_ticks() - t->present;
    LONGLONG cpu = load_cpu();
    int i;
    unsigned id = t->serial;
    g_load_thread = 0;
    load_checkpoint(status);
    t->haveIO = t->haveIO && GetProcessIoCounters(GetCurrentProcess(), &io);
    game_log("load #%u %s %s screen_ms=%.2f thread_cpu_ms=%.2f present_ms=%.2f process_read_ops=%lld process_read_bytes=%lld",
        id, t->kind, status, load_ms(end - t->start),
        cpu < 0 || t->cpu < 0 ? -1.0 : (cpu - t->cpu) / 10000.0, load_ms(present),
        t->haveIO ? (LONGLONG)(io.ReadOperationCount - t->io.ReadOperationCount) : -1LL,
        t->haveIO ? (LONGLONG)(io.ReadTransferCount - t->io.ReadTransferCount) : -1LL);
    for (i = 0; i < kLoadRows; ++i) {
        LoadRow* r = &t->stage[i];
        if (r->count)
            game_log("load #%u stage %s ms=%.2f n=%u max_ms=%.2f read_ms=%.2f",
                id, r->name, load_ms(r->total), r->count, load_ms(r->peak), load_ms(r->nested));
    }
    game_log("load #%u overlapping details: buffered_ms=%.2f reads=%u requested_bytes=%lld size_ms=%.2f queries=%u unpack_ms=%.2f unpacks=%u",
        id, load_ms(t->reads.total), t->reads.count, t->reads.nested, load_ms(t->sizes.total),
        t->sizes.count, load_ms(t->unpack.total), t->unpack.count);
    for (i = 0; i < kLoadExtensions; ++i) {
        LoadRow* r = &t->files[i];
        if (r->count)
            game_log("load #%u file %s ms=%.2f n=%u max_ms=%.2f requested_bytes=%lld",
                id, r->name, load_ms(r->total), r->count, load_ms(r->peak), r->nested);
    }
    for (i = 0; i < kLoadRows; ++i) {
        LoadRow* r = &t->profile[i];
        if (r->count)
            game_log("load #%u scope %s inclusive_ms=%.2f self_ms=%.2f n=%u max_ms=%.2f",
                id, r->name, load_ms(r->total), load_ms(r->total - r->nested), r->count, load_ms(r->peak));
    }
    inner_report(id);
    if (!strcmp(t->kind, "map") || !strcmp(t->kind, "map+save")) {
        game_log("load #%u fast JPEG workers=%d queued=%u hits=%u waits=%u sync=%u native=%u peak_bytes=%u",
            id, g_jpg.count, g_jpg.used, g_jpg.hits, g_jpg.waits, g_jpg.sync, g_jpg.fallback, g_jpg.peak);
        game_log("load #%u JPEG order ranked=%u prefetched_pixels=%llu submitted_pixels=%llu",
            id, g_jpg.ranked, g_jpg.prefetchedPixels, g_jpg.submittedPixels);
        jpg_order_report();
        surface_report();
        kf_cache_report();
        map_fast_report();
        map_unload_report();
        screen_fast_report();
        image_transfer_report();
    }
    game_log("load #%u end unclosed_scopes=%d skipped_scopes=%d", id, t->depth + t->lost, t->truncated);
}

/* In 1.05 the game selects one of these static progress tables before
   opening the screen. A save on the current map skips map initialization. */
static const char* load_kind(const void* plan) {
    if (plan == g_base + 0x46c488) return "map";
    if (plan == g_base + 0x46c898) return "map+save";
    if (plan == g_base + 0x46c690) return "same-map-save";
    if (plan == g_base + 0x46bca0) return "ai";
    if (plan == g_base + 0x468630) return "startup";
    if (plan == g_base + 0x46caa0 || plan == g_base + 0x468838) return NULL; /* save, shutdown */
    return "other";
}

static void __fastcall load_begin(const void* plan, unsigned char flag) {
    LoadTrace* t = &g_load_trace;
    const char* kind = load_kind(plan);
    texture_close();
    if (load_active()) {
        LONGLONG now = load_ticks();
        load_slice("tail", now);
        load_report("replaced", now);
    }
    if (!kind || !config_log() || g_load_thread) {
        texture_open(plan, flag);
        return;
    }
    memset(t, 0, sizeof *t);
    memset(&g_inner, 0, sizeof g_inner);
    t->kind = kind;
    t->serial = ++g_load_serial;
    g_crash.kind = kind;
    g_crash.stage = "opening";
    g_crash.count = 0;
    g_crash.serial = t->serial;
    load_checkpoint("begin");
    t->haveIO = GetProcessIoCounters(GetCurrentProcess(), &t->io);
    t->cpu = load_cpu();
    t->present = stats_present_ticks();
    t->start = t->last = load_ticks();
    t->busy = 1; /* begin can call end to dispose of the previous screen */
    g_load_thread = GetCurrentThreadId();
    texture_open(plan, flag);
    load_slice("screen.open", load_ticks());
    t->busy = 0;
}

static void __fastcall load_progress(const char* label, void* edx, float fraction) {
    LoadTrace* t = &g_load_trace;
    if (!load_active() || t->busy) {
        g_load_progress(label, edx, fraction);
        return;
    }
    t->busy = 1;
    LoadRow* row = load_slice(label, load_ticks());
    g_crash.stage = row->name;
    g_crash.count = row->count;
    if ((row->count == 1 && (!strcmp(row->name, "MP_GM_LEVEL_INIT4") || !strcmp(row->name, "MP_GM_LOAD1"))) ||
        ((row->count == 1 || !(row->count % 100)) && !strcmp(row->name, "MP_GM_LEVEL_INIT3")))
        load_checkpoint("progress");
    g_load_progress(label, edx, fraction);
    load_slice("screen.update", load_ticks());
    t->busy = 0;
}

static void __cdecl load_end(void) {
    LoadTrace* t = &g_load_trace;
    texture_close();
    if (!load_active() || t->busy) {
        g_load_end();
        return;
    }
    t->busy = 1;
    load_slice("tail", load_ticks());
    g_load_end();
    load_slice("screen.close", load_ticks());
    load_report("closed", t->last);
}

/* The save header is read before the game decides whether it needs a new
   map. Track this interval separately, outside the loading screen total. */
static void __fastcall load_request(void* mode, void* edx) {
    int action = 0;
    if (!config_log() || !mode || !rd((unsigned char*)mode + 0xb4, &action, sizeof action) ||
        (action != 1 && action != 2)) {
        g_load_request(mode, edx);
        return;
    }
    unsigned previous = g_load_serial;
    LONGLONG start = load_ticks();
    /* A game error dialog can catch the exception above this call. Observe
       only exceptions escaping the request, never every first-chance throw. */
    __try {
        g_load_request(mode, edx);
    } __except (crash_record("load request exception", GetExceptionInformation())) {
        /* crash_record always returns EXCEPTION_CONTINUE_SEARCH. */
    }
    if (g_load_serial == previous + 1 && g_load_trace.start >= start && !g_load_thread)
        game_log("load #%u before_screen_ms=%.2f", g_load_serial, load_ms(g_load_trace.start - start));
}

/* Install begin last: a missing end marker must never leave profiling
   active during gameplay. R_Profile and unpack details are optional. */
static void load_probe_install(int reads, int sizes) {
    static const unsigned char openSig[] = {0x51,0xa1,0xc0,0xfc,0x8a,0,0x85,0xc0,0x53,0x56,0x8a,0xda,0x8b,0xf1};
    static const unsigned char stepSig[] = {0x83,0xec,0x0c,0xa1,0xc0,0xfc,0x8a,0,0x85,0xc0,0x89,0x4c,0x24,0x08};
    static const unsigned char closeSig[] = {0x8b,0x0d,0xc4,0xfc,0x8a,0,0x56,0x33,0xf6,0x3b,0xce,0x74,0x22};
    static const unsigned char requestSig[] = {0x55,0x8b,0xec,0x6a,0xff,0x68,0x90,0x94,0x78,0,0x64,0xa1,0,0,0,0};
    void* begin = find_sig(0x1824f0, openSig, sizeof openSig);
    void* step = find_sig(0x182770, stepSig, sizeof stepSig);
    void* end = find_sig(0x1826a0, closeSig, sizeof closeSig);
    HMODULE rl = GetModuleHandleW(L"rlmfc.dll");
    if (!begin || !step || !end ||
        !install_hook(end, (void*)load_end, (void**)&g_load_end) ||
        !install_hook(step, (void*)load_progress, (void**)&g_load_progress) ||
        !install_hook(begin, (void*)load_begin, (void**)&g_load_begin)) {
        game_log("load probe unavailable");
        return;
    }
    int request = install_hook(find_sig(0x51960, requestSig, sizeof requestSig),
        (void*)load_request, (void**)&g_load_request);
    int unpack = rl && install_hook((void*)GetProcAddress(rl, "?decompress@R_File@@AAEPAXPAXPBX@Z"),
        (void*)load_unpack, (void**)&g_load_unpack);
    int scopes = rl && install_hook((void*)GetProcAddress(rl, "??1R_Profile@@QAE@XZ"),
        (void*)load_profile_end, (void**)&g_load_profile_end) &&
        install_hook((void*)GetProcAddress(rl, "??0R_Profile@@QAE@PBD@Z"), (void*)load_profile, (void**)&g_load_profile);
    game_log("load probe ready: stages 1 request %d scopes %d read %d size %d unpack %d", request, scopes, reads, sizes, unpack);
    inner_install();
    kf_cache_install(rl);
    screen_fast_install();
}
