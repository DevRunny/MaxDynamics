static void map_fast_test(void) {
    static const DWORD mask[] = {0x00ff0000,0xff00ff00,0x000000ff,0x00001c76,0x00000032,0x00000096,0xffffffff};
    static const BYTE alpha[] = {76,150,28,29,6,16,255};
    static const DWORD src[] = {0x00010203,0x28374655,0xb0c0d0e0,0xfffffffe};
    static const DWORD expected[] = {
        0x00010203,0x19222c36,0x28374655,
        0x6e78828d,0x969da5ac,0xaeb4b9be,
        0xb0c0d0e0,0xe1e7edf2,0xfffffffe
    };
    DWORD dst[32];
    unsigned short mode, single = 0x007f;
    unsigned i, csr = _mm_getcsr();
    __asm fnstcw mode
    __asm fldcw single
    _mm_setcsr(0x1f80);

    /* 0x001c76 distinguishes the engine's single precision from double.
       The final pixels exercise both directions of ties-to-even. */
    for (i = 0; i < _countof(dst); ++i) dst[i] = 0x87123456;
    CHECK(map_mask_try(dst + 1, mask, _countof(mask), 1));
    for (i = 0; i < _countof(mask); ++i)
        CHECK(dst[1 + i] == (0x123456 | ((DWORD)alpha[i] << 24)));
    CHECK(dst[0] == 0x87123456 && dst[8] == 0x87123456);
    CHECK(!map_mask_try(dst, dst + 1, 7, 1));
    CHECK(!map_mask_try(dst, mask, 0, 1));
    CHECK(!map_mask_try(dst, mask, 1, 4097));

    /* Non-integral sampling, clamped last row and column, all four channels. */
    CHECK(map_resize_try(dst + 1, src, 3, 3, 2, 2, 1));
    CHECK(!memcmp(dst + 1, expected, sizeof expected));
    CHECK(dst[0] == 0x87123456 && dst[10] == 0x87123456);
    CHECK(map_resize_try(dst, src, 2, 2, 1, 1, 1));
    CHECK(dst[0] == src[0] && dst[3] == src[0]);
    CHECK(!map_resize_try(dst + 1, dst, 3, 3, 2, 2, 1));
    CHECK(!map_resize_try(dst, src, 3, 3, 2, 2, 0));
    CHECK(!map_resize_try(dst, src, 30, 1, 1, 1, 1)); /* 29 * 9 exceeds one texel */
    _mm_setcsr(0x1f80 | _MM_ROUND_DOWN);
    CHECK(!map_mask_try(dst, mask, 1, 1));
    _mm_setcsr(csr);
    __asm fldcw mode
}
