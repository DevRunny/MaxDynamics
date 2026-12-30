/* Test the queue with a native-style owner, without loading grphmfc. */
static const BYTE jpg_test_module[0x12200];
static unsigned jpg_test_alive, jpg_test_fail;
static void* __fastcall jpg_test_empty(void* owner, void* edx) {
    TransferImage* t = (TransferImage*)owner;
    CHECK(texture_active());
    t->live = 1;
    t->vtable = (void*)(jpg_test_module + 0x1210c);
    return owner;
}

static void __fastcall jpg_test_allocate(void* owner, void* edx, unsigned w, unsigned h) {
    TransferImage* t = (TransferImage*)owner;
    CHECK(texture_active());
    if (jpg_test_fail) RaiseException(0xe06d7363u, 0, 0, NULL);
    t->pixels = malloc(w * h * 4);
    if (t->pixels) ++jpg_test_alive;
    t->width = w;
    t->height = h;
}

static void __fastcall jpg_test_destroy(void* owner, void* edx) {
    TransferImage* t = (TransferImage*)owner;
    CHECK(texture_active());
    if (t->pixels) {
        --jpg_test_alive;
        free(t->pixels);
        t->pixels = NULL;
    }
}

static void jpg_direct_test(const BYTE* data, unsigned len, const BYTE* rgb) {
    BYTE span[17 * 11 * 4 + 2];
    JpgImage out;
    TransferImage dst = {0};
    JpgQueue* q = &g_jpg;
    const BYTE* module = jpg_gr;
    void* (__fastcall *empty)(void*, void*) = jpg_empty;
    void (__fastcall *destroy)(void*, void*) = jpg_destroy;
    void (__fastcall *construct)(void*, void*, unsigned, unsigned) = jpg_construct;
    memset(span, 0x7d, sizeof span);
    CHECK(!jpg_decode_to(data, len, &out, 0, span + 1, sizeof span - 3));
    CHECK(!out.pixels && span[1] == 0x7d);
    CHECK(!jpg_decode_to(data, len - 2, &out, 0, span + 1, sizeof span - 2));
    CHECK(!out.pixels);
    CHECK(jpg_decode_to(data, len, &out, 0, span + 1, sizeof span - 2));
    CHECK(out.pixels == span + 1 && !memcmp(rgb, span + 1, sizeof span - 2));
    CHECK(span[0] == 0x7d && span[sizeof span - 1] == 0x7d);

    jpg_gr = jpg_test_module;
    jpg_empty = jpg_test_empty;
    jpg_construct = jpg_test_allocate;
    jpg_destroy = jpg_test_destroy;
    g_texture_thread = GetCurrentThreadId();
    jpg_empty(&dst, NULL);
    /* Leave the first job queued so the main thread must take over. */
    q->count = 1;
    jpg_submit_named(data, len, NULL);
    jpg_submit_named(data, len - 2, NULL);
    q->count = 0;
    q->directLimit = q->used;
    q->reserved = jpgPixelBudget;
    jpg_prepare();
    CHECK(!q->prepared && !jpg_test_alive);
    q->reserved = 0;
    jpg_prepare();
    CHECK(q->prepared == 2 && jpg_test_alive == 2 && q->reserved == 2 * (sizeof span - 2));
    if (jpg_take(data, len, &out) && out.owner) {
        CHECK(!jpg_adopt(&dst, &out, jpg_gr));
        dst.vtable = NULL;
        CHECK(!jpg_adopt(&dst, &out, jpg_gr + 0x2e50));
        jpg_empty(&dst, NULL);
        dst.width = 3;
        CHECK(!jpg_adopt(&dst, &out, jpg_gr + 0x2e50));
        dst.width = 0;
        CHECK(jpg_adopt(&dst, &out, jpg_gr + 0x2e50));
        CHECK(!out.owner->pixels && dst.pixels == out.pixels);
        jpg_release_owner(out.owner);
        CHECK(dst.pixels && !memcmp(dst.pixels, rgb, sizeof span - 2));
        jpg_destroy(&dst, NULL);
    } else CHECK(0);
    CHECK(!jpg_take(data, len - 2, &out));
    CHECK(!jpg_test_alive && !q->compressed && !q->reserved && q->adopted == 1);

    /* A timed-out worker relinquishes its buffer to the loading thread. */
    q->count = 1;
    jpg_submit_named(data, len, NULL);
    q->count = 0;
    q->directLimit = q->used;
    jpg_prepare();
    CHECK(jpg_test_alive == 1);
    q->jobs[q->used - 1].state = jpgCanceled;
    q->canceled = 1;
    jpg_prepare();
    CHECK(!q->canceled && !q->reserved && !q->compressed && !jpg_test_alive);

    /* Allocation failure leaves the normal private decoder available. */
    q->count = 1;
    jpg_submit_named(data, len, NULL);
    q->count = 0;
    q->directLimit = q->used;
    jpg_test_fail = 1;
    jpg_prepare();
    jpg_test_fail = 0;
    CHECK(!q->directLimit && q->rejected == 1 && !q->reserved && !jpg_test_alive);
    jpg_queue_stop();
    memset(q, 0, sizeof *q);

    /* Shutdown must join all workers before destroying unclaimed images. */
    q->deferred = 1;
    jpg_queue_start();
    if (q->count) {
        for (int i = 0; i < 16; ++i) jpg_submit_named(data, len, NULL);
        AcquireSRWLockExclusive(&q->lock);
        q->directLimit = q->used;
        q->deferred = 0;
        ReleaseSRWLockExclusive(&q->lock);
        jpg_prepare();
        CHECK(q->prepared == 16 && jpg_test_alive == 16);
    }
    jpg_queue_stop();
    CHECK(!q->reserved && !q->compressed && !jpg_test_alive);
    memset(q, 0, sizeof *q);
    g_texture_thread = 0;
    jpg_gr = module;
    jpg_empty = empty;
    jpg_construct = construct;
    jpg_destroy = destroy;
}
