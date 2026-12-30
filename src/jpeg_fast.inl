/* Map JPEGs are read together, then consumed individually by G_Image.
   Workers see compressed bytes and plain pixel spans. Only the loading
   thread ever touches the game allocator, image objects or Direct3D. */
#include <process.h>
#include <setjmp.h>
#include <stdlib.h>
#include <jpeglib.h>
#include "jpeg_idct.inl"

enum {
    jpgWorkers = 3, jpgSlots = 320, jpgMaxBytes = 8 << 20,
    jpgMaxPixels = 8 << 20, jpgInputBudget = 48 << 20, jpgPixelBudget = 64 << 20
};
typedef struct {
    unsigned width, height;
    unsigned char* pixels;
    TransferImage* owner; /* assigned when the loading thread takes a result */
} JpgImage;

typedef struct {
    struct jpeg_error_mgr error;
    jmp_buf jump;
} JpgError;

static void jpg_error(j_common_ptr c) {
    longjmp(((JpgError*)c->err)->jump, 1);
}

static void jpg_message(j_common_ptr c, int level) {
    if (level < 0) jpg_error(c); /* Never accept a partially decoded/truncated image. */
}

/* JCS_EXT_BGRX leaves the fourth byte unspecified. G_Image uses BGR0. */
static void jpg_bgr0(unsigned char* dst, const unsigned char* src, unsigned n) {
    unsigned i = 0;
    const __m128i mask = _mm_set1_epi32(0xffffff);
    for (; i + 16 <= n; i += 16) {
        __m128i v = _mm_loadu_si128((const __m128i*)(src + i));
        _mm_storeu_si128((__m128i*)(dst + i), _mm_and_si128(v, mask));
    }
    for (; i < n; i += 4) {
        if (dst != src) memcpy(dst + i, src + i, 3);
        dst[i + 3] = 0;
    }
}

static int jpg_read(struct jpeg_decompress_struct* c, const unsigned char* data, unsigned len,
    JpgImage* out, int headerOnly, unsigned char* buffer, unsigned size) {
    jpeg_create_decompress(c);
    jpeg_mem_src(c, data, len);
    if (jpeg_read_header(c, TRUE) != JPEG_HEADER_OK || c->data_precision != 8 ||
        c->num_components != 3 || (c->jpeg_color_space != JCS_YCbCr && c->jpeg_color_space != JCS_RGB) ||
        !c->image_width || !c->image_height || c->image_width > 4096 || c->image_height > 4096 ||
        c->image_width * c->image_height > jpgMaxPixels) return 0;
    out->width = c->image_width;
    out->height = c->image_height;
    if (headerOnly) return 1;
    c->dct_method = JDCT_FLOAT;
    c->do_fancy_upsampling = TRUE;
    c->do_block_smoothing = TRUE;
    c->out_color_space = JCS_EXT_BGRX;
    unsigned bytes = out->width * out->height * 4;
    if (buffer && size != bytes) return 0;
    out->pixels = buffer ? buffer : (unsigned char*)malloc(bytes);
    if (!out->pixels || !jpeg_start_decompress(c) || c->output_components != 4 ||
        c->output_width != out->width || c->output_height != out->height) return 0;
    jpg_select_idct(c);
    while (c->output_scanline < out->height) {
        JSAMPROW rows[16];
        unsigned count = out->height - c->output_scanline;
        if (count > 16) count = 16;
        for (unsigned i = 0; i < count; ++i)
            rows[i] = out->pixels + (c->output_scanline + i) * out->width * 4;
        unsigned rowsRead = jpeg_read_scanlines(c, rows, count);
        if (!rowsRead) return 0;
        if (buffer) jpg_bgr0(rows[0], rows[0], rowsRead * out->width * 4);
    }
    return jpeg_finish_decompress(c);
}

static int jpg_guard(struct jpeg_decompress_struct* c, const unsigned char* data, unsigned len,
    JpgImage* out, int headerOnly, unsigned char* buffer, unsigned size) {
    JpgError err;
    c->err = jpeg_std_error(&err.error);
    err.error.error_exit = jpg_error;
    err.error.emit_message = jpg_message;
    int ok;
    if (setjmp(err.jump)) ok = 0;
    else ok = jpg_read(c, data, len, out, headerOnly, buffer, size);
    jpeg_destroy_decompress(c);
    return ok;
}

static int jpg_decode_to(const unsigned char* data, unsigned len, JpgImage* out, int headerOnly,
                         unsigned char* buffer, unsigned size) {
    /* Keep mutable state outside the setjmp frame. */
    struct jpeg_decompress_struct c = {0};
    memset(out, 0, sizeof *out);
    if (!data || len < 4 || len > jpgMaxBytes || data[0] != 0xff || data[1] != 0xd8) return 0;
    int ok = jpg_guard(&c, data, len, out, headerOnly, buffer, size);
    if (!ok) {
        if (!buffer) free(out->pixels);
        memset(out, 0, sizeof *out);
    }
    return ok;
}

static int jpg_decode(const unsigned char* data, unsigned len, JpgImage* out, int headerOnly) {
    return jpg_decode_to(data, len, out, headerOnly, NULL, 0);
}

static void jpg_copy(void* dest, const JpgImage* src) {
    jpg_bgr0((unsigned char*)dest, src->pixels, src->width * src->height * 4);
}

enum { jpgEmpty, jpgQueued, jpgRunning, jpgReady, jpgAbandoned, jpgCanceled };
typedef struct {
    int state;
    unsigned char* data;
    unsigned length, size, width;
    unsigned char* buffer;
    TransferImage* owner;
    JpgImage output;
    char name[256];
} JpgJob;

typedef struct {
    SRWLOCK lock;
    CONDITION_VARIABLE wake;
    HANDLE workers[jpgWorkers];
    int count, stopping;
    unsigned used, compressed, reserved, peak, hits, sync, fallback, waits;
    int deferred;
    unsigned ranked, order[jpgSlots];
    unsigned inputMode, inputCompressed, named, catalogBytes;
    unsigned directLimit, next, canceled, prepared, adopted, copied, rejected;
    ULONGLONG directBytes;
    LONGLONG prepareTicks, initialTicks, waitTicks, constructTicks, copyTicks;
    ULONGLONG prefetchedPixels, submittedPixels;
    JpgJob jobs[jpgSlots];
} JpgQueue;
static JpgQueue g_jpg;
static volatile DWORD g_texture_thread;
static int g_texture_opening;

static int texture_active(void) {
    return g_texture_thread && g_texture_thread == GetCurrentThreadId();
}

/* Return the game allocation to its owner outside the queue lock. */
static TransferImage* jpg_discard(JpgJob* job) {
    JpgQueue* q = &g_jpg;
    TransferImage* owner = job->owner;
    if (job->state != jpgQueued || job->buffer) q->reserved -= job->size;
    q->compressed -= job->length;
    free(job->data);
    if (!job->buffer) free(job->output.pixels);
    memset(job, 0, sizeof *job);
    return owner;
}

static void (__fastcall *jpg_construct)(void*, void*, unsigned, unsigned);
#include "jpeg_direct.inl"

static unsigned __stdcall jpg_worker(void* context) {
    JpgQueue* q = (JpgQueue*)context;
    AcquireSRWLockExclusive(&q->lock);
    while (!q->stopping) {
        JpgJob* job = NULL;
        for (unsigned i = 0; !q->deferred && i < q->used; ++i) {
            JpgJob* candidate = q->jobs + q->order[i];
            if (candidate->state == jpgQueued) {
                /* Do not let smaller, later textures crowd out the next large one. */
                if (candidate->buffer || (i >= q->directLimit &&
                    candidate->size <= jpgPixelBudget - q->reserved)) job = candidate;
                break;
            }
        }
        if (!job) {
            SleepConditionVariableSRW(&q->wake, &q->lock, INFINITE, 0);
            continue;
        }
        job->state = jpgRunning;
        if (!job->buffer) q->reserved += job->size;
        if (q->reserved > q->peak) q->peak = q->reserved;
        ReleaseSRWLockExclusive(&q->lock);
        jpg_decode_to(job->data, job->length, &job->output, 0, job->buffer, job->size);
        AcquireSRWLockExclusive(&q->lock);
        if (job->state == jpgAbandoned) {
            job->state = jpgCanceled;
            ++q->canceled;
        } else job->state = jpgReady;
        WakeAllConditionVariable(&q->wake);
    }
    ReleaseSRWLockExclusive(&q->lock);
    return 0;
}

static void jpg_queue_start(void) {
    JpgQueue* q = &g_jpg;
    SYSTEM_INFO sys;
    GetSystemInfo(&sys);
    for (int i = 0; i < jpgWorkers && (DWORD)(i + 1) < sys.dwNumberOfProcessors; ++i) {
        HANDLE worker = (HANDLE)_beginthreadex(NULL, 0, jpg_worker, q, 0, NULL);
        if (!worker) break;
        q->workers[q->count++] = worker;
    }
}

static void jpg_queue_stop(void) {
    JpgQueue* q = &g_jpg;
    AcquireSRWLockExclusive(&q->lock);
    q->stopping = 1;
    WakeAllConditionVariable(&q->wake);
    ReleaseSRWLockExclusive(&q->lock);
    for (int i = 0; i < q->count; ++i) {
        WaitForSingleObject(q->workers[i], INFINITE);
        CloseHandle(q->workers[i]);
        q->workers[i] = NULL;
    }
    for (unsigned i = 0; i < q->used; ++i)
        if (q->jobs[i].state) jpg_release_owner(jpg_discard(q->jobs + i));
    q->canceled = 0;
}

static void jpg_submit_named(const unsigned char* data, unsigned len, const char* name) {
    JpgQueue* q = &g_jpg;
    JpgImage info;
    if (!q->count || q->used >= jpgSlots || len < 4 || len > jpgMaxBytes || !data) return;
    AcquireSRWLockExclusive(&q->lock);
    int fits = len <= jpgInputBudget - q->compressed;
    ReleaseSRWLockExclusive(&q->lock);
    if (!fits) return;
    unsigned char* copy = (unsigned char*)malloc(len);
    if (!copy || !rd(data, copy, len) || !jpg_decode(copy, len, &info, 1)) {
        free(copy);
        return;
    }
    AcquireSRWLockExclusive(&q->lock);
    if (!q->used && name && *name && time_category_orig) q->deferred = 1;
    q->order[q->used] = q->used;
    JpgJob* job = q->jobs + q->used++;
    if (name && *name) {
        strcpy_s(job->name, sizeof job->name, name);
        ++q->named;
    }
    job->data = copy;
    job->length = len;
    job->width = info.width;
    job->size = info.width * info.height * 4;
    q->submittedPixels += job->size / 4;
    job->state = jpgQueued;
    q->compressed += len;
    if (!q->deferred) WakeConditionVariable(&q->wake);
    ReleaseSRWLockExclusive(&q->lock);
}

/* Exact content match also handles reused pointers and copies made by
   the import code. A queued job can be taken over by the loading thread. */
static int jpg_take(const unsigned char* data, unsigned len, JpgImage* out) {
    JpgQueue* q = &g_jpg;
    int ok = 0, takeover = 0;
    TransferImage* unused = NULL;
    AcquireSRWLockExclusive(&q->lock);
    for (unsigned i = 0; i < q->used; ++i) {
        JpgJob* job = q->jobs + i;
        if (!job->state || job->state == jpgAbandoned || job->state == jpgCanceled ||
            job->length != len || memcmp(data, job->data, len)) continue;
        /* A different loader may request pixels before reading categories. */
        q->deferred = 0;
        if (job->state == jpgRunning) {
            ULONGLONG start = GetTickCount64();
            LONGLONG wait = load_active() ? load_ticks() : 0;
            ++q->waits;
            while (job->state == jpgRunning) {
                ULONGLONG dt = GetTickCount64() - start;
                if (dt >= 50 || !SleepConditionVariableSRW(&q->wake, &q->lock, 50 - (DWORD)dt, 0)) break;
            }
            if (wait) q->waitTicks += load_ticks() - wait;
            if (job->state == jpgRunning) {
                job->state = jpgAbandoned;
                break;
            }
        }
        if (job->state == jpgQueued && job->buffer) {
            job->state = jpgRunning;
            ReleaseSRWLockExclusive(&q->lock);
            jpg_decode_to(job->data, job->length, &job->output, 0, job->buffer, job->size);
            AcquireSRWLockExclusive(&q->lock);
            job->state = jpgReady;
            takeover = 1;
        }
        if (job->state == jpgReady && job->output.pixels) {
            *out = job->output;
            out->owner = job->owner;
            job->owner = NULL;
            job->output.pixels = NULL;
            if (takeover) ++q->sync;
            else {
                ++q->hits;
                q->prefetchedPixels += job->size / 4;
            }
            ok = 1;
        }
        unused = jpg_discard(job);
        WakeAllConditionVariable(&q->wake);
        break;
    }
    ReleaseSRWLockExclusive(&q->lock);
    jpg_release_owner(unused);
    return ok;
}

static void (__fastcall *jpg_import_orig)(void*, void*, void*);
static void (__fastcall *jpg_load_orig)(void*, void*, char*, int);
static void* (__fastcall *jpg_pixels)(void*, void*);

#include "jpeg_order.inl"

static void __fastcall jpg_import(void* self, void* edx, void* file) {
    struct { void* type; int format; const unsigned char* data; int len; } entry;
    char name[256] = {0};
    if (texture_active() && g_jpg.count && time_category_orig) jpg_entry_name(file, name);
    jpg_import_orig(self, edx, file);
    if (texture_active() && rd(self, &entry, sizeof entry) && entry.type == g_base + 0x3d2570 &&
        entry.format == 4 && entry.len > 0) jpg_submit_named(entry.data, entry.len, name);
}

static void __fastcall jpg_load(void* self, void* edx, char* data, int len) {
    if (!texture_active() || !data || len <= 0) {
        jpg_load_orig(self, edx, data, len);
        return;
    }
    JpgImage decoded;
    if (!jpg_take((unsigned char*)data, len, &decoded)) {
        if (!jpg_decode((unsigned char*)data, len, &decoded, 0)) {
            ++g_jpg.fallback;
            jpg_load_orig(self, edx, data, len);
            return;
        }
        ++g_jpg.sync;
    }
    __try {
        if (!decoded.owner || !jpg_adopt(self, &decoded, _ReturnAddress())) {
            LONGLONG start = load_active() ? load_ticks() : 0;
            jpg_construct(self, NULL, decoded.width, decoded.height);
            LONGLONG ready = start ? load_ticks() : 0;
            jpg_copy(jpg_pixels(self, NULL), &decoded);
            if (start) {
                g_jpg.constructTicks += ready - start;
                g_jpg.copyTicks += load_ticks() - ready;
            }
            ++g_jpg.copied;
        }
    } __finally {
        if (decoded.owner) jpg_release_owner(decoded.owner);
        else free(decoded.pixels);
    }
    jpg_prepare();
}

static void jpg_install(HMODULE gr) {
    static const unsigned char importSig[] = {0x8b,0x44,0x24,4,0x50,0xe8,0x16,0xfa,1,0,0xa1,8,0x10,0x8b,0};
    static const unsigned char loadSig[] = {0x55,0x8b,0xec,0x6a,0xff,0x68};
    unsigned char* module = (unsigned char*)gr;
    if (!gr) return;
    void* load = (void*)GetProcAddress(gr, "?loadJPG@G_Image@@IAEXPADH@Z");
    jpg_construct = (void*)GetProcAddress(gr, "?construct@G_Image@@QAEXII@Z");
    jpg_pixels = (void*)GetProcAddress(gr, "?getImageData@G_Image@@QBEPAVG_Color@@XZ");
    if (!load || load != inner_entry(gr, 0x4200, loadSig, sizeof loadSig) ||
        (void*)jpg_construct != module + 0x2920 || (void*)jpg_pixels != module + 0x25d0 ||
        !install_hook(load, (void*)jpg_load, (void**)&jpg_load_orig)) {
        game_log("load fast JPEG unavailable");
        return;
    }
    int planned = jpg_order_install(GetModuleHandleW(L"rlmfc.dll"));
    jpg_direct_install(gr);
    int queued = install_hook(find_sig(0x1d9ca0, importSig, sizeof importSig), (void*)jpg_import, (void**)&jpg_import_orig);
    game_log("load fast JPEG ready, prefetch %d material order %d", queued, planned && time_category_orig != NULL);
}
