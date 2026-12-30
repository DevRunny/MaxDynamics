#include "jpeg_direct_test.inl"

/* Build a small, deliberately odd-sized JPEG entirely in memory. */
static unsigned char* jpg_sample(unsigned long* len, int gray) {
    struct jpeg_compress_struct c = {0};
    struct jpeg_error_mgr err;
    unsigned char* data = NULL;
    unsigned char row[17 * 3];
    c.err = jpeg_std_error(&err);
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, &data, len);
    c.image_width = 17;
    c.image_height = 11;
    c.input_components = gray ? 1 : 3;
    c.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, 96, TRUE);
    jpeg_start_compress(&c, TRUE);
    while (c.next_scanline < c.image_height) {
        JSAMPROW ptr = row;
        for (int x = 0; x < 17; ++x) {
            row[x * 3] = 220;
            row[x * 3 + 1] = (unsigned char)(50 + 10 * c.next_scanline);
            row[x * 3 + 2] = (unsigned char)(10 + x);
        }
        jpeg_write_scanlines(&c, &ptr, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    return data;
}

static int jpg_native_calls;
static void __fastcall jpg_test_native(void* self, void* edx, char* data, int len) {
    ++jpg_native_calls;
}

static const unsigned char* __fastcall jpg_test_address(void* file, void* edx) {
    return file;
}

static unsigned __fastcall jpg_test_position(void* file, void* edx) { return 4; }
static unsigned __fastcall jpg_test_size(void* file, void* edx) { return 32; }

static const unsigned char* __fastcall jpg_test_stream(void* file, void* edx) { return NULL; }

static void jpg_stream_test(const unsigned char* catalog) {
    /* A mode 2 memory file has no base address. Stream offsets can be
       absolute archive positions. The read cache may have another owner. */
    unsigned char file[0x34] = {0};
    struct { unsigned char pad[12]; JpgCache b; } cache = {0};
    JpgStream s = {file, 16, 20, 48, 0, (const unsigned char*)&cache};
    JpgStream* stream = &s;
    JpgCache* b = &cache.b;
    JpgWindow w;
    char name[256] = {0};
    file[0x16] = 2;
    memcpy(file + 0x2b, &stream, sizeof stream);
    b->data = catalog;
    b->cursor = catalog + 4;
    b->start = 16;
    b->capacity = 32;
    b->remaining = 28;
    b->owner = stream;
    jpg_address = jpg_test_stream;
    CHECK(!jpg_window(file, &w));
    jpg_stream_type = file;
    CHECK(jpg_window(file, &w) && w.before == 4 && w.after == 28 && w.cursor == catalog + 4);
    jpg_entry_name(file, name);
    CHECK(!strcmp(name, "X") && g_jpg.inputMode == 2);
    g_jpg.deferred = 1;
    jpg_material_order(file);
    CHECK(!g_jpg.deferred && g_jpg.ranked == 2 && g_jpg.order[0] == 2 && g_jpg.catalogBytes == 28);
    CHECK(s.pos == 20 && b->cursor == catalog + 4 && b->remaining == 28);

    ++s.pos;
    CHECK(!jpg_window(file, &w));
    --s.pos;
    ++b->cursor;
    CHECK(!jpg_window(file, &w));
    --b->cursor;
    ++b->remaining;
    CHECK(!jpg_window(file, &w));
    --b->remaining;
    b->owner = NULL;
    CHECK(!jpg_window(file, &w));
    b->owner = stream;
    b->compressed = 1;
    CHECK(!jpg_window(file, &w) && g_jpg.inputCompressed);
    g_jpg.deferred = 1;
    for (unsigned i = 0; i < g_jpg.used; ++i) g_jpg.order[i] = i;
    jpg_material_order(file);
    CHECK(!g_jpg.deferred && !g_jpg.ranked && g_jpg.order[0] == 0 && g_jpg.order[2] == 2);
    jpg_stream_type = NULL;
}

static void jpg_order_test(void) {
    /* A and B have been imported before C. The first material uses C
       with a B mask. The second refers to C again. A should stay last. */
    unsigned char catalog[] = {
        13,20,1,'X',
        20,1, 13,20,1,'M', 13,20,1,'c', 13,20,1,'B', 14,0,14,0,
        13,20,1,'N', 20,1, 13,20,1,'M', 13,20,1,'C', 13,20,0, 14,1,14,0
    };
    unsigned order[jpgSlots];
    char name[256] = {0};
    g_jpg.used = 3;
    for (unsigned i = 0; i < g_jpg.used; ++i) {
        g_jpg.order[i] = i;
        g_jpg.jobs[i].name[0] = (char)('A' + i);
    }
    CHECK(jpg_rank(catalog + 4, sizeof catalog - 4, order) == 2);
    CHECK(order[0] == 2 && order[1] == 1 && order[2] == 0);
    for (unsigned n = 0; n < sizeof catalog - 4; ++n) {
        unsigned matched = jpg_rank(catalog + 4, n, order);
        CHECK(matched <= 2 && order[0] + order[1] + order[2] == 3);
    }
    jpg_address = jpg_test_address;
    jpg_position = jpg_test_position;
    jpg_size = jpg_test_size;
    jpg_entry_name(catalog, name);
    CHECK(!strcmp(name, "X"));
    g_texture_thread = GetCurrentThreadId();
    g_jpg.deferred = 1;
    jpg_material_order(catalog);
    CHECK(!g_jpg.deferred && g_jpg.ranked == 2 && g_jpg.order[0] == 2 && g_jpg.order[2] == 0);
    jpg_stream_test(catalog);
    g_texture_thread = 0;
    jpg_address = NULL;
    jpg_position = jpg_size = NULL;
    memset(&g_jpg, 0, sizeof g_jpg);
}

static void jpg_fast_test(void) {
    jpg_order_test();
    unsigned long len = 0, grayLen = 0;
    unsigned char* data = jpg_sample(&len, 0);
    unsigned char* gray = jpg_sample(&grayLen, 1);
    unsigned char rgb[17 * 11 * 4], parallel[17 * 11 * 4];
    JpgImage reference, out;
    CHECK(!jpg_decode(gray, grayLen, &out, 0));
    CHECK(!jpg_decode(data, len - 2, &out, 0) && !out.pixels);
    CHECK(!jpg_decode(data, jpgMaxBytes + 1, &out, 0));
    CHECK(!jpg_decode(NULL, len, &out, 0));
    CHECK(jpg_decode(data, len, &reference, 0));
    if (reference.pixels) {
        CHECK(reference.width == 17 && reference.height == 11);
        jpg_copy(rgb, &reference);
        CHECK(rgb[0] < 30 && rgb[2] > 200 && rgb[1] < rgb[10 * 17 * 4 + 1]);
        for (int i = 3; i < sizeof rgb; i += 4) CHECK(!rgb[i]);
        jpg_direct_test(data, len, rgb);
        free(reference.pixels);
    }
    jpg_load_orig = jpg_test_native;
    jpg_load(NULL, NULL, (char*)data, len); /* outside a load */
    g_texture_thread = GetCurrentThreadId();
    jpg_load(NULL, NULL, (char*)gray, grayLen);
    CHECK(jpg_native_calls == 2 && g_jpg.fallback == 1);
    jpg_load_orig = NULL;
    jpg_queue_start();
    if (g_jpg.count) {
        jpg_submit_named(gray, grayLen, NULL);
        CHECK(!g_jpg.used);
        for (int i = 0; i < 16; ++i) jpg_submit_named(data, len, NULL);
        CHECK(g_jpg.used == 16 && !g_jpg.named);
        data[len - 1] ^= 1;
        CHECK(!jpg_take(data, len, &out)); /* same address, different bytes */
        data[len - 1] ^= 1;
        AcquireSRWLockExclusive(&g_jpg.lock);
        while (g_jpg.jobs[0].state != jpgReady)
            if (!SleepConditionVariableSRW(&g_jpg.wake, &g_jpg.lock, 2000, 0)) break;
        ReleaseSRWLockExclusive(&g_jpg.lock);
        if (jpg_take(data, len, &out)) {
            jpg_copy(parallel, &out);
            CHECK(!memcmp(rgb, parallel, sizeof rgb));
            free(out.pixels);
        } else CHECK(0);
        CHECK(g_jpg.hits == 1 && g_jpg.peak <= jpgPixelBudget);
    }
    texture_close(); /* cancel outstanding jobs without consuming them */
    CHECK(!g_jpg.compressed && !g_jpg.reserved && !texture_active());
    CHECK(!jpg_take(data, len, &out));
    memset(&g_jpg, 0, sizeof g_jpg);
    free(gray);
    free(data);
    if (!failed) puts("parallel JPEG, native fallback, D3DX conversion and triangle filter test ok");
}
