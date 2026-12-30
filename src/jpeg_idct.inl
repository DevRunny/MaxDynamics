/* Full-size, 8-bit JPEGs only. The original IJG decoder truncates the
   signed transform before rounding from eighths of a sample. Rounding
   after adding 128.5 gives slightly different colors in dark texels.
   libjpeg-turbo supplies the dequantization factors for the scaled
   Arai, Agui and Nakajima transform (JDCT_FLOAT). */
#if LIBJPEG_TURBO_VERSION_NUMBER != 3002002 || JPEG_LIB_VERSION != 62
#error Verify the private IDCT interface before upgrading libjpeg-turbo.
#endif
#include <jpegint.h>
#include <emmintrin.h>

/* Four independent 8-point transforms. Pair k with 8-k. */
static __forceinline void jpg_aan(__m128 x[8]) {
    const __m128 root2 = _mm_set1_ps(1.414213562f);
    __m128 a = _mm_add_ps(x[0], x[4]);
    __m128 b = _mm_sub_ps(x[0], x[4]);
    __m128 c = _mm_add_ps(x[2], x[6]);
    __m128 d = _mm_sub_ps(_mm_mul_ps(_mm_sub_ps(x[2], x[6]), root2), c);
    __m128 even0 = _mm_add_ps(a, c), even3 = _mm_sub_ps(a, c);
    __m128 even1 = _mm_add_ps(b, d), even2 = _mm_sub_ps(b, d);

    __m128 sum17 = _mm_add_ps(x[1], x[7]), diff17 = _mm_sub_ps(x[1], x[7]);
    __m128 sum53 = _mm_add_ps(x[5], x[3]), diff53 = _mm_sub_ps(x[5], x[3]);
    __m128 mix = _mm_mul_ps(_mm_add_ps(diff17, diff53), _mm_set1_ps(1.847759065f));
    __m128 odd0 = _mm_add_ps(sum17, sum53);
    __m128 odd1 = _mm_sub_ps(_mm_sub_ps(mix, _mm_mul_ps(diff53, _mm_set1_ps(2.613125930f))), odd0);
    __m128 odd2 = _mm_sub_ps(_mm_mul_ps(_mm_sub_ps(sum17, sum53), root2), odd1);
    __m128 odd3 = _mm_sub_ps(_mm_sub_ps(mix, _mm_mul_ps(diff17, _mm_set1_ps(1.082392200f))), odd2);

    x[0] = _mm_add_ps(even0, odd0);
    x[7] = _mm_sub_ps(even0, odd0);
    x[1] = _mm_add_ps(even1, odd1);
    x[6] = _mm_sub_ps(even1, odd1);
    x[2] = _mm_add_ps(even2, odd2);
    x[5] = _mm_sub_ps(even2, odd2);
    x[3] = _mm_add_ps(even3, odd3);
    x[4] = _mm_sub_ps(even3, odd3);
}

static void jpg_idct(j_decompress_ptr c, jpeg_component_info* component,
                     JCOEFPTR block, JSAMPARRAY rows, JDIMENSION col) {
    const float* scale = (const float*)component->dct_table;
    __m128 work[2][8];
    int group, i;
    (void)c;
    /* Solid blocks are common in the large texture packs. */
    if (!(block[1] | block[8])) {
        __m128i ac = _mm_srli_si128(_mm_loadu_si128((const __m128i*)block), 2);
        for (i = 8; i < 64; i += 8)
            ac = _mm_or_si128(ac, _mm_loadu_si128((const __m128i*)(block + i)));
        if (_mm_movemask_epi8(_mm_cmpeq_epi8(ac, _mm_setzero_si128())) == 0xffff) {
            int value = 128 + (((int)(block[0] * scale[0]) + 4) >> 3);
            __m128i fill = _mm_set1_epi8((char)(value < 0 ? 0 : value > 255 ? 255 : value));
            for (i = 0; i < 8; ++i)
                _mm_storel_epi64((__m128i*)(rows[i] + col), fill);
            return;
        }
    }
    for (group = 0; group < 2; ++group) {
        __m128 v[8];
        for (i = 0; i < 8; ++i) {
            int k = i * 8 + group * 4;
            __m128i s = _mm_loadl_epi64((const __m128i*)(block + k));
            __m128i t = _mm_unpacklo_epi16(s, _mm_srai_epi16(s, 15));
            v[i] = _mm_mul_ps(_mm_cvtepi32_ps(t), _mm_loadu_ps(scale + k));
        }
        jpg_aan(v);
        _MM_TRANSPOSE4_PS(v[0], v[1], v[2], v[3]);
        _MM_TRANSPOSE4_PS(v[4], v[5], v[6], v[7]);
        for (i = 0; i < 4; ++i) {
            work[0][group * 4 + i] = v[i];
            work[1][group * 4 + i] = v[i + 4];
        }
    }
    for (group = 0; group < 2; ++group) {
        __m128* v = work[group];
        jpg_aan(v);
        _MM_TRANSPOSE4_PS(v[0], v[1], v[2], v[3]);
        _MM_TRANSPOSE4_PS(v[4], v[5], v[6], v[7]);
        for (i = 0; i < 4; ++i) {
            __m128i lo = _mm_cvttps_epi32(v[i]), hi = _mm_cvttps_epi32(v[i + 4]);
            __m128i t = _mm_packs_epi32(lo, hi);
            t = _mm_adds_epi16(t, _mm_set1_epi16(128 * 8 + 4));
            t = _mm_srai_epi16(t, 3);
            _mm_storel_epi64((__m128i*)(rows[group * 4 + i] + col), _mm_packus_epi16(t, t));
        }
    }
}

static void jpg_select_idct(j_decompress_ptr c) {
    int i;
    if (!c->idct || !c->master || c->master->lossless || c->data_precision != 8 ||
        c->dct_method != JDCT_FLOAT || c->num_components != 3)
        return;
    for (i = 0; i < c->num_components; ++i)
        if (c->comp_info[i].DCT_scaled_size != DCTSIZE || !c->comp_info[i].dct_table) return;
    for (i = 0; i < c->num_components; ++i)
        c->idct->inverse_DCT[i] = jpg_idct;
}
