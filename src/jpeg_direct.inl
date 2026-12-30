/* A ranked texture can decode into a parked G_Image. Only the loading
   thread owns that object. The worker receives a pointer and a byte count,
   and cannot publish partial pixels on failure or cancellation. */
static void* (__fastcall *jpg_empty)(void*, void*);
static void (__fastcall *jpg_destroy)(void*, void*);
static const BYTE* jpg_gr;

static void jpg_release_owner(TransferImage* owner) {
    if (!owner) return;
    jpg_destroy(owner, NULL);
    free(owner);
}

static TransferImage* jpg_owner(unsigned width, unsigned height) {
    TransferImage* owner = (TransferImage*)calloc(1, sizeof *owner);
    if (!owner) return NULL;
    jpg_empty(owner, NULL);
    /* 1.05 construct(w,h) throws a C++ memory exception on allocation
       failure. The empty object is still safe to destroy. */
    __try {
        jpg_construct(owner, NULL, width, height);
    } __except (GetExceptionCode() == 0xe06d7363u ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        jpg_release_owner(owner);
        return NULL;
    }
    if (owner->vtable != jpg_gr + 0x1210c || owner->live != 1 || !owner->pixels ||
        owner->width != width || owner->height != height || owner->aux || owner->bitmap ||
        owner->dds || owner->ddsSize) {
        jpg_release_owner(owner);
        return NULL;
    }
    return owner;
}

/* Rank order is committed before the workers start. They stop at the
   first unprepared entry, so the load thread can drop the lock around
   game allocations without another worker claiming that slot or budget. */
static void jpg_prepare(void) {
    JpgQueue* q = &g_jpg;
    AcquireSRWLockExclusive(&q->lock);
    for (unsigned i = 0; q->canceled && i < q->used; ++i) {
        JpgJob* job = q->jobs + i;
        if (job->state != jpgCanceled) continue;
        TransferImage* owner = jpg_discard(job);
        --q->canceled;
        WakeAllConditionVariable(&q->wake);
        ReleaseSRWLockExclusive(&q->lock);
        jpg_release_owner(owner);
        AcquireSRWLockExclusive(&q->lock);
    }
    while (!q->stopping && q->next < q->directLimit) {
        JpgJob* job = q->jobs + q->order[q->next];
        if (job->state != jpgQueued) {
            ++q->next;
            continue;
        }
        if (job->size > jpgPixelBudget - q->reserved) break;
        ReleaseSRWLockExclusive(&q->lock);
        LONGLONG start = load_active() ? load_ticks() : 0;
        TransferImage* owner = jpg_owner(job->width, job->size / 4 / job->width);
        if (start) q->prepareTicks += load_ticks() - start;
        AcquireSRWLockExclusive(&q->lock);
        if (!owner) {
            /* Existing buffers keep their reservations. All later jobs
               may use the normal private decoder allocations. */
            q->directLimit = 0;
            ++q->rejected;
            WakeAllConditionVariable(&q->wake);
            break;
        }
        job->owner = owner;
        job->buffer = (unsigned char*)owner->pixels;
        q->reserved += job->size;
        if (q->reserved > q->peak) q->peak = q->reserved;
        ++q->prepared;
        ++q->next;
        WakeConditionVariable(&q->wake);
    }
    ReleaseSRWLockExclusive(&q->lock);
}

/* 1.05 material temporaries replace the default vtable after construction.
   image_transfer_install checks that caller and its destruction path.
   construct(format,...) resets fields from +4 and keeps the vtable. */
static int jpg_target_type(const void* type) {
    return type == jpg_gr + 0x1210c ||
        (g_transfer_e2 && g_transfer_gr == jpg_gr && g_base && type == g_base + 0x3cbe80);
}

/* Only loadBuffer's JPG case, with a freshly reset image. Retain the
   target vtable, and leave the parked object empty for its destructor. */
static int jpg_adopt(void* self, const JpgImage* decoded, const void* caller) {
    TransferImage* target = (TransferImage*)self;
    TransferImage* owner = decoded->owner;
    TransferImage state;
    if (!jpg_gr || caller != jpg_gr + 0x2e50 || !target || !rd(target, &state, sizeof state) ||
        !jpg_target_type(state.vtable) || state.live != 1 || state.pixels || state.aux ||
        state.bitmap || state.dds || state.ddsSize || state.width || state.height ||
        owner->pixels != decoded->pixels || owner->width != decoded->width || owner->height != decoded->height)
        return 0;
    target->width = decoded->width;
    target->height = decoded->height;
    target->pixels = owner->pixels;
    owner->pixels = NULL;
    ++g_jpg.adopted;
    g_jpg.directBytes += decoded->width * decoded->height * 4;
    return 1;
}

static void jpg_direct_install(HMODULE gr) {
    static const BYTE caller[] = {0x8b,0x45,0x10,0x8b,0x55,0x0c,0x50,0x52,0xe8,0xb0,0x13,0,0};
    static const BYTE reset[] = {0x33,0xc0,0x88,0x41,4,0x89,0x41,5,0x89,0x41,0x0d,0x89,0x41,9,0x89,0x41,0x11};
    static const BYTE dims[] = {0x8b,0x4d,8,0x8b,0x55,0x0c,0x89,0x4f,0x19,0x8b,0x4d,0xf4,0x89,0x47,5,0x89,0x57,0x1d};
    static const BYTE release[] = {0x56,0x8b,0xf1,0x8a,0x46,4,0x84,0xc0,0x74,0x49,0x8b,0x46,5,0x85,0xc0,0x74,0x13};
    jpg_empty = (void*)GetProcAddress(gr, "??0G_Image@@QAE@XZ");
    jpg_destroy = (void*)GetProcAddress(gr, "??1G_Image@@UAE@XZ");
    if ((BYTE*)jpg_empty != (BYTE*)gr + 0x2650 || (BYTE*)jpg_destroy != (BYTE*)gr + 0x27c0 ||
        !inner_entry(gr, 0x2e43, caller, sizeof caller) || !inner_entry(gr, 0x2d90, reset, sizeof reset) ||
        !inner_entry(gr, 0x2a32, dims, sizeof dims) || !inner_entry(gr, 0x2d30, release, sizeof release)) {
        game_log("load direct JPEG unavailable");
        return;
    }
    jpg_gr = (BYTE*)gr;
}
