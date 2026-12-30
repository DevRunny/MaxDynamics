/* 1.05 serializes textures in file order, then reads them by material.
   Use bounded snapshots of the memory file only to choose work order.
   Never seek, read through the game cursor, or match pixels by filename. */
static const unsigned char* (__fastcall *jpg_address)(void*, void*);
static unsigned (__fastcall *jpg_position)(void*, void*);
static unsigned (__fastcall *jpg_size)(void*, void*);
static const void* jpg_stream_type;

static int jpg_order_install(HMODULE rl) {
    /* Check how R_MemoryFile::read selects the backend and how
       R_FileStream::read locates the cache and its compression flag. */
    static const unsigned char backend[] = {0x83,0x7b,0x16,1,0x75,0x1b,0x8b,0x73,2};
    static const unsigned char cache[] = {0x8b,0x45,0x14,0x8a,0x48,0x20,0x84,0xc9,0x0f,0x84,0x81,1,0,0};
    if (!rl) return 0;
    if (inner_entry(rl, 0x17601, backend, sizeof backend) && inner_entry(rl, 0x145b3, cache, sizeof cache))
        jpg_stream_type = (const void*)GetProcAddress(rl, "??_7R_FileStream@@6B@");
    jpg_position = (void*)GetProcAddress(rl, "?getPosition@R_MemoryFile@@QBEIXZ");
    jpg_size = (void*)GetProcAddress(rl, "?getSize@R_MemoryFile@@QBEIXZ");
    if (jpg_position && jpg_size)
        jpg_address = (void*)GetProcAddress(rl, "?getAddress@R_MemoryFile@@QBEPBXXZ");
    return jpg_address != NULL;
}

static void jpg_order_report(void) {
    game_log("load #%u JPEG prepare_ms=%.2f initial_ms=%.2f refill_ms=%.2f wait_ms=%.2f construct_ms=%.2f copy_ms=%.2f",
        g_load_trace.serial, load_ms(g_jpg.prepareTicks), load_ms(g_jpg.initialTicks),
        load_ms(g_jpg.prepareTicks - g_jpg.initialTicks), load_ms(g_jpg.waitTicks),
        load_ms(g_jpg.constructTicks), load_ms(g_jpg.copyTicks));
    game_log("load #%u JPEG prepared=%u direct=%u copy_bytes_saved=%llu copied=%u rejected=%u",
        g_load_trace.serial, g_jpg.prepared, g_jpg.adopted, g_jpg.directBytes, g_jpg.copied, g_jpg.rejected);
    game_log("load #%u JPEG input mode=%u compressed=%u named=%u catalog_bytes=%u",
        g_load_trace.serial, g_jpg.inputMode, g_jpg.inputCompressed, g_jpg.named, g_jpg.catalogBytes);
}

typedef struct {
    const unsigned char* cursor;
    unsigned before, after;
} JpgWindow;

/* R_MemoryFile mode 2 uses a shared R_FileStream cache instead of a
   contiguous file. Its owner and positions can change on the next read.
   Inspect only the current uncompressed window, on the loading thread. */
typedef struct {
    const void* type;
    unsigned start, pos, end, unread;
    const unsigned char* cache;
} JpgStream;

#pragma pack(push, 1)
typedef struct {
    const unsigned char *data, *cursor;
    unsigned start, capacity, remaining;
    unsigned char compressed;
    const void* owner;
} JpgCache;
#pragma pack(pop)
C_ASSERT(sizeof(JpgStream) == 0x18);
C_ASSERT(sizeof(JpgCache) == 0x19);

static int jpg_window(void* file, JpgWindow* out) {
    if (!file || !jpg_address) return 0;
    unsigned pos = jpg_position(file, NULL), size = jpg_size(file, NULL);
    if (pos > size) return 0;
    const unsigned char* base = jpg_address(file, NULL);
    if (base) {
        g_jpg.inputMode = 1;
        g_jpg.inputCompressed = 0;
        if ((ULONG_PTR)base + size < (ULONG_PTR)base) return 0;
        out->cursor = base + pos;
        out->before = pos;
        out->after = size - pos;
        return 1;
    }
    const unsigned char* f = (const unsigned char*)file;
    const void* stream;
    JpgStream s;
    JpgCache b;
    if (!jpg_stream_type || !rd(f + 0x16, &g_jpg.inputMode, 4) || g_jpg.inputMode != 2 ||
        !rd(f + 0x2b, &stream, sizeof stream) || !stream || !rd(stream, &s, sizeof s) ||
        s.type != jpg_stream_type || s.start > s.pos || s.pos > s.end ||
        s.end - s.start != size || s.pos - s.start != pos ||
        !s.cache || !rd(s.cache + 0x0c, &b, sizeof b)) return 0;
    g_jpg.inputCompressed = b.compressed;
    if (b.compressed || b.owner != stream || !b.data || b.start > s.pos ||
        b.capacity > 0x40000 || (ULONG_PTR)b.data + b.capacity < (ULONG_PTR)b.data) return 0;
    unsigned used = s.pos - b.start;
    if (used > b.capacity || (ULONG_PTR)b.cursor != (ULONG_PTR)b.data + used ||
        b.remaining > b.capacity - used || b.remaining > size - pos) return 0;
    out->cursor = b.cursor;
    out->before = used < pos ? used : pos;
    out->after = b.remaining;
    return 1;
}

static void jpg_entry_name(void* file, char name[256]) {
    /* At TI import the cursor is just past the tagged string preceding
       the format and compressed image size. Ignore other encodings. */
    unsigned char tail[258];
    JpgWindow w;
    if (!jpg_window(file, &w)) return;
    unsigned n = w.before < sizeof tail ? w.before : sizeof tail;
    if (n < 4 || !rd(w.cursor - n, tail, n)) return;
    for (unsigned i = n - 3; i-- > 0;) {
        if (tail[i] == 0x0d && tail[i+1] == 0x14 && tail[i+2] == n-i-3) {
            unsigned len = tail[i+2];
            memcpy(name, tail+i+3, len);
            name[len] = 0;
            return;
        }
    }
}

typedef struct {
    const unsigned char *p, *end;
} JpgCatalog;

static int jpg_number(JpgCatalog* c, unsigned* result) {
    if (c->p == c->end) return 0;
    unsigned width = 0x15u - *c->p++;
    if (width < 1 || width > 4 || width > (unsigned)(c->end - c->p)) return 0;
    *result = 0;
    memcpy(result, c->p, width);
    c->p += width;
    return 1;
}

static int jpg_label(JpgCatalog* c, char name[256]) {
    unsigned len;
    if (c->p == c->end || *c->p++ != 0x0d || !jpg_number(c, &len) ||
        len > 255 || len > (unsigned)(c->end - c->p)) return 0;
    if (name) {
        memcpy(name, c->p, len);
        name[len] = 0;
    }
    c->p += len;
    return 1;
}

/* Within one category, read the display name, color and opacity paths,
   and two booleans. Unknown records leave remaining jobs in import order. */
static unsigned jpg_rank(const unsigned char* bytes, unsigned len, unsigned order[jpgSlots]) {
    JpgCatalog c = {bytes, bytes + len};
    unsigned char seen[jpgSlots] = {0};
    unsigned ranked = 0;
    do {
        unsigned count;
        if (!jpg_number(&c, &count) || count > jpgSlots) break;
        for (unsigned i = 0; i < count; ++i) {
            char rgb[256], alpha[256];
            if (!jpg_label(&c, NULL) || !jpg_label(&c, rgb) || !jpg_label(&c, alpha) ||
                c.end - c.p < 4 || c.p[0] != 0x0e || c.p[2] != 0x0e) goto done;
            c.p += 4;
            for (int k = 0; k < 2; ++k) {
                const char* path = k ? alpha : rgb;
                if (!*path) continue;
                for (unsigned j = 0; j < g_jpg.used; ++j) {
                    if (seen[j] || _stricmp(path, g_jpg.jobs[j].name)) continue;
                    seen[j] = 1;
                    order[ranked++] = j;
                    break;
                }
            }
        }
    } while (ranked < g_jpg.used && jpg_label(&c, NULL));
done:
    for (unsigned i = 0, pos = ranked; i < g_jpg.used; ++i)
        if (!seen[i]) order[pos++] = i;
    return ranked;
}

static void jpg_material_order(void* file) {
    JpgQueue* q = &g_jpg;
    if (!texture_active() || !q->deferred) return;
    /* Only the load thread changes deferred. Workers cannot start a job
       until the order is committed under the lock. */
    unsigned order[jpgSlots], ranked = 0;
    JpgWindow w;
    if (jpg_window(file, &w) && w.after) {
        unsigned len = w.after < 65536 ? w.after : 65536;
        unsigned char* bytes = (unsigned char*)malloc(len);
        if (bytes && rd(w.cursor, bytes, len)) {
            q->catalogBytes = len;
            ranked = jpg_rank(bytes, len, order);
        }
        free(bytes);
    }
    AcquireSRWLockExclusive(&q->lock);
    if (ranked) memcpy(q->order, order, q->used * sizeof *order);
    q->ranked = ranked;
    q->directLimit = jpg_gr && q->count ? ranked : 0;
    q->deferred = 0;
    WakeAllConditionVariable(&q->wake);
    ReleaseSRWLockExclusive(&q->lock);
    jpg_prepare();
    q->initialTicks = q->prepareTicks;
}
