/* Synthetic codecs, no renderer or game files needed. */
static void __fastcall surface_test_write(SurfaceCodec* dst, void* edx, UINT y, UINT z, const __m128* row) {
    CHECK(y < dst->height && z == 0);
    if (dst->pitch < dst->width * sizeof(*row)) {
        CHECK(0);
        return;
    }
    if (y < dst->height) memcpy(dst->bits + y * dst->pitch, row, dst->width * sizeof(*row));
}

static void surface_axis_test(SurfaceBlit* op) {
    DWORD rgb[4][9];
    SurfaceCodec target = *op->dst;
    SurfaceBlit one = {op->src, &target, 4};
    int saved = g_surface_fma, supported = surface_has_fma();
    int axis, fma;
    target.bits = (BYTE*)rgb;
    target.pitch = sizeof rgb[0];
    for (axis = 0; axis < 2; ++axis) {
        DWORD alpha = axis ? 0 : 0xff000000;
        target.width = axis ? 8 : 4;
        target.height = axis ? 2 : 4;
        target.format = axis ? 22 : 21;
        for (fma = 0; fma <= supported; ++fma) {
            g_surface_fma = fma;
            memset(rgb, 0xcc, sizeof rgb);
            CHECK(surface_try(&one));
            CHECK(rgb[0][0] == (alpha | 0x0e0254));
            CHECK(rgb[0][1] == (alpha | (axis ? 0x54000e : 0x020000)));
            CHECK(rgb[target.height - 1][target.width - 1] == (alpha | 0x005402));
            CHECK(rgb[0][target.width] == 0xcccccccc);
        }
    }
    g_surface_fma = saved;

    /* A half rounds up. The preceding float must still round down. */
    {
        __m128 pixel = _mm_setr_ps(0.5f, 0.4999999701976776f, 0.75f, 1.f);
        target.format = 21;
        target.width = 1;
        surface_write_bgra(rgb[0], target.width, target.format, &pixel);
        CHECK(rgb[0][0] == 0xff807fbf);
    }
}

static void surface_workers_test(void) {
    enum { w = 385, h = 387, inPitch = (2 * w + 1) * 4, outPitch = (w + 1) * 4 };
    BYTE* input = (BYTE*)malloc(inPitch * 2 * h);
    BYTE* reference = (BYTE*)malloc(outPitch * h);
    BYTE* result = (BYTE*)malloc(outPitch * h);
    SurfaceCodec s = {0}, d = {0};
    SurfaceBlit op = {&s, &d, 4};
    int saved = g_surface_fma;
    unsigned seed = 41;
    CHECK(input && reference && result);
    if (!input || !reference || !result) goto done;
    for (UINT i = 0; i < inPitch * 2 * h; ++i) {
        seed = seed * 1664525u + 1013904223u;
        input[i] = (BYTE)(seed >> 24);
    }
    s.kind = d.kind = s.depth = d.depth = 1;
    s.format = 21;
    s.bits = input;
    s.pitch = inPitch;
    d.width = w;
    d.height = h;
    d.pitch = outPitch;
    for (UINT axis = 0; axis < 2; ++axis) {
        s.width = axis ? w : 2 * w;
        s.height = axis ? 2 * h : h;
        d.format = axis ? 22 : 21;
        /* Simulate an unavailable pool, then compare every byte of the
           parallel output, including padding and the last partial strip. */
        surface_workers_stop();
        surface_reset();
        g_surface_pool.tried = 1;
        g_surface_fma = 0;
        d.bits = reference;
        memset(reference, 0xcc, outPitch * h);
        CHECK(surface_try(&op) && !g_surface.parallel);
        surface_workers_stop();
        d.bits = result;
        for (int i = 0; i < 2; ++i) {
            g_surface_fma = i && surface_has_fma();
            memset(result, 0xcc, outPitch * h);
            CHECK(surface_try(&op));
            CHECK(!memcmp(reference, result, outPitch * h));
            CHECK(!g_surface_pool.batch.scratch && g_surface.workerRows <= g_surface.totalRows);
        }
        CHECK(g_surface_pool.tried && g_surface_pool.count <= surfaceMaxWorkers);
        if (g_surface_pool.work)
            CHECK(g_surface.parallel == 2 && g_surface.totalRows == 2 * h);
    }
done:
    surface_workers_stop();
    surface_reset();
    g_surface_fma = saved;
    CHECK(!g_surface_pool.work && !g_surface_pool.tried);
    free(input);
    free(reference);
    free(result);
}

static void surface_half_test(void) {
    /* Compare both axes against the full float model. Include exact
       half-steps at both wrap boundaries, padded rows and random data. */
    enum { w = 64, h = 17 };
    DWORD input[2*h][2*w+1], output[h][w+1], expected[w];
    __m128 row[w];
    unsigned seed = 173;
    for (UINT axis = 0; axis < 2; ++axis) {
        SurfaceRows r = {(BYTE*)input, (BYTE*)output, sizeof input[0], sizeof output[0],
                         w, h, axis ? 1 : 2, axis ? 2 : 1, 21, .5f, axis ? .4375f : .375f};
        for (int pattern = 0; pattern < 2; ++pattern) {
            for (UINT y = 0; y < h * r.y; ++y) {
                for (UINT x = 0; x < w * r.x; ++x) {
                    seed = seed * 1664525u + 1013904223u;
                    input[y][x] = pattern ? seed : ((axis ? y : x) & 1 ? 0x7f0080ffu : 0x80ff7f00u);
                }
            }
            for (r.format = 21; r.format <= 22; ++r.format) {
                for (r.wide = 0; r.wide <= 1; ++r.wide) {
                    memset(output, 0xcc, sizeof output);
                    surface_draw_rows(&r, row, 0, h);
                    for (UINT y = 0; y < h; ++y) {
                        surface_filter_row(&r, row, y);
                        surface_write_bgra(expected, w, r.format, row);
                        CHECK(!memcmp(expected,output[y],sizeof expected));
                        CHECK(output[y][w] == 0xcccccccc);
                    }
                }
            }
        }
    }
}

static void surface_box_test(void) {
    DWORD pixels[4][5] = {0}, result[2][3];
    SurfaceCodec s = {0}, d = {0};
    SurfaceBlit op = {&s,&d,5};
    s.kind = d.kind = s.depth = d.depth = 1;
    s.bits = (BYTE*)pixels;
    d.bits = (BYTE*)result;
    s.pitch = sizeof pixels[0];
    d.pitch = sizeof result[0];
    s.width = s.height = 4;
    d.width = d.height = 2;
    pixels[0][0] = 0xff030201;
    pixels[2][2] = pixels[3][2] = pixels[2][3] = pixels[3][3] = 0xffffffff;
    for (DWORD fmt = 21; fmt <= 22; ++fmt) {
        s.format = d.format = fmt;
        memset(result,0xcc,sizeof result);
        CHECK(surface_try(&op));
        CHECK(result[0][0] == (fmt == 21 ? 0x40010100u : 0x00010100u));
        CHECK(!result[0][1] && !result[1][0]);
        CHECK(result[1][1] == (fmt == 21 ? 0xffffffffu : 0x00ffffffu));
        CHECK(result[0][2] == 0xcccccccc && result[1][2] == 0xcccccccc);
    }
    d.format = 21;
    CHECK(!surface_try(&op)); /* mixed codecs */
    s.format = 21;
    s.height = 2;
    CHECK(!surface_try(&op));
    s.height = 4;
    d.bits = s.bits;
    CHECK(!surface_try(&op));
}

static void surface_fast_test(void) {
    DWORD pixels[4][9] = {0}, rgb[4][9];
    float result[2][2][4] = {0};
    void* methods[] = {NULL, NULL, (void*)surface_test_write};
    SurfaceCodec s = {0}, d = {0};
    SurfaceBlit op = {&s, &d, 4};
    unsigned x, y;
    s.kind = d.kind = s.depth = d.depth = 1;
    s.format = d.format = 21;
    s.bits = (BYTE*)pixels;
    s.width = 8;
    s.height = 4;
    s.pitch = sizeof pixels[0];
    d.format = 20; /* request the original row encoder via our test callback */
    d.methods = methods;
    d.width = d.height = 2;
    d.bits = (BYTE*)result;
    d.pitch = sizeof result[0];
    for (y = 0; y < 4; ++y)
        for (x = 0; x < 8; ++x) pixels[y][x] = 0xff000000;
    pixels[0][0] |= 0xff;
    pixels[3][7] |= 0xff00;
    pixels[1][1] |= 0xff0000;
    surface_axis_test(&op);
    surface_workers_test();
    surface_half_test();
    surface_box_test();

    /* 4x2 triangle reduction, including both wrap boundaries and alpha. */
    CHECK(surface_try(&op));
    for (y = 0; y < 2; ++y) {
        for (x = 0; x < 2; ++x) {
            CHECK(result[y][x][0] == (x ? 0.f : y ? 8.f : 56.f) / 512.f);
            CHECK(result[y][x][1] == (x ? 7.f : 1.f) * (y ? 7.f : 1.f) / 512.f);
            CHECK(result[y][x][2] == (x ? 1.f : 7.f) * (y ? 1.f : 7.f) / 512.f);
            CHECK(result[y][x][3] == 1.f);
        }
    }

    d.width = 3;
    CHECK(!surface_try(&op));
    d.width = 2;
    d.format = 0x31545844; /* DXT1 */
    CHECK(!surface_try(&op));
    d.format = 21;
    op.filter = 5;
    CHECK(!surface_try(&op));

    op.filter = 1;
    d.bits = (BYTE*)rgb;
    d.width = s.width;
    d.height = s.height;
    d.pitch = s.pitch;
    d.format = 22;
    memset(rgb, 0xcc, sizeof rgb);
    CHECK(surface_try(&op));
    for (y = 0; y < 4; ++y) {
        for (x = 0; x < 8; ++x) CHECK(rgb[y][x] == (pixels[y][x] & 0xffffff));
        CHECK(rgb[y][8] == 0xcccccccc);
    }
    s.key = 1;
    CHECK(!surface_try(&op));
    s.key = 0;
    d.pitch = 4 * d.width - 1;
    CHECK(!surface_try(&op));
    d.pitch = s.pitch;
    d.bits = s.bits + 4;
    CHECK(!surface_try(&op));
}
