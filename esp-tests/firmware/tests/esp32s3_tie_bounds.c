/*
idf-build-file:
  dependencies:
    - unity
*/
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"

static uint8_t aligned_in[64] __attribute__((aligned(16)));
static uint8_t aligned_out[64] __attribute__((aligned(16)));

void setUp(void) {}
void tearDown(void) {}

static void init_q0_q1_and_guard(void)
{
    for (int i = 0; i < 16; i++) {
        aligned_in[i] = (uint8_t)(0x01 + i);
        aligned_in[16 + i] = (uint8_t)(0x11 + i);
        aligned_in[32 + i] = (uint8_t)(0xa0 + i);
    }
    uint8_t *p = aligned_in;
    asm volatile(
        "ee.vld.128.ip q0, %0, 16\n"
        "ee.vld.128.ip q1, %0, 16\n"
        "ee.vld.128.ip q2, %0, 0\n"
        "ee.vld.128.ip q7, %0, 0\n"
        : "+a"(p) :: "memory");
}

static void store_q0_q1_q2_q7(uint8_t out[64])
{
    uint8_t *p = out;
    asm volatile(
        "ee.vst.128.ip q0, %0, 16\n"
        "ee.vst.128.ip q1, %0, 16\n"
        "ee.vst.128.ip q2, %0, 16\n"
        "ee.vst.128.ip q7, %0, 16\n"
        : "+a"(p) :: "memory");
}

static void test_slcxxp_srcxxp_bounds(void)
{
    static const uint32_t shifts[] = {
        0, 1, 15, 16, 17, 31, 32, 0x100, 0x100000u, 0x7fffffffu, 0xfffffffeu, 0xffffffffu
    };
    const uint32_t ad = 5;

    for (size_t idx = 0; idx < sizeof(shifts) / sizeof(shifts[0]); idx++) {
        uint32_t shift_in = shifts[idx];
        uint32_t shift = (shift_in & 0xfu) + 1u;
        uint8_t expected[32];

        /* ee.slcxxp.2q */
        init_q0_q1_and_guard();
        uint32_t as = shift_in;
        asm volatile("ee.slcxxp.2q q1, q0, %0, %1" : "+a"(as) : "a"(ad));
        store_q0_q1_q2_q7(aligned_out);

        TEST_ASSERT_EQUAL_UINT32((uint32_t)(shift_in + ad), as);
        memset(expected, 0, shift);
        memcpy(expected + shift, aligned_in, 32 - shift);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, aligned_out, 32);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 32, aligned_out + 32, 16);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 32, aligned_out + 48, 16);

        /* ee.srcxxp.2q */
        init_q0_q1_and_guard();
        as = shift_in;
        asm volatile("ee.srcxxp.2q q1, q0, %0, %1" : "+a"(as) : "a"(ad));
        store_q0_q1_q2_q7(aligned_out);

        TEST_ASSERT_EQUAL_UINT32((uint32_t)(shift_in + ad), as);
        memcpy(expected, aligned_in + shift, 32 - shift);
        memset(expected + (32 - shift), 0, shift);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, aligned_out, 32);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 32, aligned_out + 32, 16);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 32, aligned_out + 48, 16);
    }
}

static void test_sar_byte_width_and_consumers(void)
{
    static const uint32_t values[] = {
        0x0, 0x3, 0xf, 0x10, 0x13, 0x1f, 0xc8, 0xff, 0xffffffffu
    };

    for (size_t idx = 0; idx < sizeof(values) / sizeof(values[0]); idx++) {
        uint32_t w = values[idx];
        uint32_t r = 0;
        uint32_t shift = w & 0xfu;

        asm volatile("wur.sar_byte %0" :: "a"(w));
        asm volatile("rur.sar_byte %0" : "=a"(r));
        TEST_ASSERT_EQUAL_UINT32(shift, r);

        /* ee.src.q and ee.src.q.qup */
        init_q0_q1_and_guard();
        asm volatile("ee.src.q q3, q0, q1");
        uint8_t *p = aligned_out;
        asm volatile("ee.vst.128.ip q3, %0, 16" : "+a"(p) :: "memory");
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + shift, aligned_out, 16);

        init_q0_q1_and_guard();
        asm volatile("ee.src.q.qup q3, q0, q1");
        p = aligned_out;
        asm volatile(
            "ee.vst.128.ip q3, %0, 16\n"
            "ee.vst.128.ip q0, %0, 16\n"
            : "+a"(p) :: "memory");
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + shift, aligned_out, 16);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 16, aligned_out + 16, 16);

        /* ee.srcq.128.st.incp */
        init_q0_q1_and_guard();
        memset(aligned_out, 0, 16);
        p = aligned_out;
        asm volatile("ee.srcq.128.st.incp q0, q1, %0" : "+a"(p) :: "memory");
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + shift, aligned_out, 16);

        /* ee.src.q.ld.ip (uses vmulas_qup_s3) */
        init_q0_q1_and_guard();
        p = aligned_in + 32;
        asm volatile("ee.src.q.ld.ip q3, %0, 16, q0, q1" : "+a"(p) :: "memory");
        p = aligned_out;
        asm volatile(
            "ee.vst.128.ip q0, %0, 16\n"
            "ee.vst.128.ip q3, %0, 16\n"
            : "+a"(p) :: "memory");
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + shift, aligned_out, 16);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + 32, aligned_out + 16, 16);

        /* ee.fft.ams.s16.ld.incp.uaup */
        init_q0_q1_and_guard();
        p = aligned_in;
        asm volatile("ee.ld.ua_state.ip %0, 16" : "+a"(p) :: "memory");
        asm volatile("ee.zero.q q4; ee.zero.q q5; ee.zero.q q6");
        asm volatile("ee.fft.ams.s16.ld.incp.uaup q3, %0, q2, q7, q4, q5, q6, 0"
                     : "+a"(p) :: "memory");
        p = aligned_out;
        asm volatile("ee.vst.128.ip q3, %0, 16" : "+a"(p) :: "memory");
        TEST_ASSERT_EQUAL_UINT8_ARRAY(aligned_in + shift, aligned_out, 16);
    }
}

static uint32_t bitrev_order(uint32_t fft_width)
{
    static const uint32_t order_map[8] = { 8, 9, 10, 3, 4, 5, 6, 7 };
    return order_map[fft_width & 0x7u];
}

static uint16_t expected_bitrev(uint32_t as, int lane, uint32_t order)
{
    if (order == 3u && lane >= 6) {
        return 0;
    }
    uint16_t mask = (uint16_t)((1u << order) - 1u);
    uint16_t x = (uint16_t)((as + (uint32_t)lane) & mask);
    uint16_t rev = 0;
    for (uint32_t i = 0; i < order; i++) {
        if (x & (1u << i)) {
            rev |= (uint16_t)(1u << (order - i - 1u));
        }
    }
    return rev > x ? rev : x;
}

static void assert_bitrev_case(uint32_t w, uint32_t as_in)
{
    uint32_t order = bitrev_order(w);
    uint16_t *fill = (uint16_t *)aligned_in;
    for (int i = 0; i < 8; i++) {
        fill[i] = 0xdead;
    }
    uint8_t *p = aligned_in;
    asm volatile("ee.vld.128.ip q0, %0, 0" : "+a"(p) :: "memory");
    asm volatile("wur.fft_bit_width %0" :: "a"(w));

    uint32_t as = as_in;
    asm volatile("ee.bitrev q0, %0" : "+a"(as));
    TEST_ASSERT_EQUAL_UINT32((uint32_t)(as_in + 8u), as);

    p = aligned_out;
    asm volatile("ee.vst.128.ip q0, %0, 16" : "+a"(p) :: "memory");
    const uint16_t *actual = (const uint16_t *)aligned_out;
    for (int i = 0; i < 8; i++) {
        TEST_ASSERT_EQUAL_UINT16(expected_bitrev(as_in, i, order), actual[i]);
    }
}

static void test_fft_bit_width_and_bitrev(void)
{
    static const uint32_t width_values[] = {
        0x0, 0x4, 0xf, 0x10, 0x14, 0xff, 0xffffffffu
    };
    for (size_t idx = 0; idx < sizeof(width_values) / sizeof(width_values[0]); idx++) {
        uint32_t w = width_values[idx];
        uint32_t r = 0;
        asm volatile("wur.fft_bit_width %0" :: "a"(w));
        asm volatile("rur.fft_bit_width %0" : "=a"(r));
        TEST_ASSERT_EQUAL_UINT32(w & 0xfu, r);
    }

    static const uint32_t bitrev_widths[] = {
        0x4, 0x6, 0x14, 0x16, 0xf4, 0xfffffff6u
    };
    for (size_t idx = 0; idx < sizeof(bitrev_widths) / sizeof(bitrev_widths[0]); idx++) {
        assert_bitrev_case(bitrev_widths[idx], 1u);
    }
}

static void test_bitrev_order_mapping(void)
{
    /* All 16 4-bit fft_bit_width encodings map low 3 bits to {8,9,10,3,4,5,6,7}. */
    for (uint32_t fw = 0; fw < 16; fw++) {
        uint32_t r = 0;
        asm volatile("wur.fft_bit_width %0" :: "a"(fw));
        asm volatile("rur.fft_bit_width %0" : "=a"(r));
        TEST_ASSERT_EQUAL_UINT32(fw, r);

        assert_bitrev_case(fw, 0u);
        assert_bitrev_case(fw, 1u);
    }

    /* Upper-bit masking, wraparound, and order-3 lane 6..7 zeroing. */
    static const uint32_t widths[] = {
        0x0, 0x1, 0x2, 0x3, 0x4, 0x5, 0x6, 0x7,
        0x8, 0xa, 0xb, 0xf, 0x10, 0x13, 0xff, 0xffffffffu
    };
    static const uint32_t as_values[] = {
        0x00000040u, 0x00000041u, 0x00000101u, 0x00000401u,
        0x00008001u, 0x0000fffcu, 0x12340401u, 0xfffffffcu
    };
    for (size_t wi = 0; wi < sizeof(widths) / sizeof(widths[0]); wi++) {
        for (size_t ai = 0; ai < sizeof(as_values) / sizeof(as_values[0]); ai++) {
            assert_bitrev_case(widths[wi], as_values[ai]);
        }
    }
}

static void load_q0_q1(const void *q0, const void *q1)
{
    memcpy(aligned_in, q0, 16);
    memcpy(aligned_in + 16, q1, 16);
    uint8_t *p = aligned_in;
    asm volatile(
        "ee.vld.128.ip q0, %0, 16\n"
        "ee.vld.128.ip q1, %0, 0\n"
        : "+a"(p) :: "memory");
}

static void store_q3(void *out)
{
    uint8_t *p = aligned_out;
    asm volatile("ee.vst.128.ip q3, %0, 0" : "+a"(p) :: "memory");
    memcpy(out, aligned_out, 16);
}

static void set_qacc20(const int32_t l[8], const int32_t h[8])
{
    uint8_t b[20];
    uint32_t w[5];
    for (int side = 0; side < 2; side++) {
        const int32_t *src = side == 0 ? l : h;
        for (int i = 0; i < 4; i++) {
            uint32_t a = (uint32_t)src[2 * i] & 0xfffffu;
            uint32_t c = (uint32_t)src[2 * i + 1] & 0xfffffu;
            b[5 * i + 0] = (uint8_t)(a & 0xffu);
            b[5 * i + 1] = (uint8_t)((a >> 8) & 0xffu);
            b[5 * i + 2] = (uint8_t)(((a >> 16) & 0xfu) | ((c & 0xfu) << 4));
            b[5 * i + 3] = (uint8_t)((c >> 4) & 0xffu);
            b[5 * i + 4] = (uint8_t)((c >> 12) & 0xffu);
        }
        memcpy(w, b, 20);
        if (side == 0) {
            asm volatile(
                "wur.qacc_l_0 %0\n wur.qacc_l_1 %1\n wur.qacc_l_2 %2\n"
                "wur.qacc_l_3 %3\n wur.qacc_l_4 %4\n"
                :: "a"(w[0]), "a"(w[1]), "a"(w[2]), "a"(w[3]), "a"(w[4]));
        } else {
            asm volatile(
                "wur.qacc_h_0 %0\n wur.qacc_h_1 %1\n wur.qacc_h_2 %2\n"
                "wur.qacc_h_3 %3\n wur.qacc_h_4 %4\n"
                :: "a"(w[0]), "a"(w[1]), "a"(w[2]), "a"(w[3]), "a"(w[4]));
        }
    }
}

static void set_qacc40(const int64_t l[4], const int64_t h[4])
{
    uint8_t b[20];
    uint32_t w[5];
    for (int side = 0; side < 2; side++) {
        const int64_t *src = side == 0 ? l : h;
        for (int i = 0; i < 4; i++) {
            uint64_t v = (uint64_t)src[i];
            for (int m = 0; m < 5; m++) {
                b[5 * i + m] = (uint8_t)((v >> (8 * m)) & 0xffu);
            }
        }
        memcpy(w, b, 20);
        if (side == 0) {
            asm volatile(
                "wur.qacc_l_0 %0\n wur.qacc_l_1 %1\n wur.qacc_l_2 %2\n"
                "wur.qacc_l_3 %3\n wur.qacc_l_4 %4\n"
                :: "a"(w[0]), "a"(w[1]), "a"(w[2]), "a"(w[3]), "a"(w[4]));
        } else {
            asm volatile(
                "wur.qacc_h_0 %0\n wur.qacc_h_1 %1\n wur.qacc_h_2 %2\n"
                "wur.qacc_h_3 %3\n wur.qacc_h_4 %4\n"
                :: "a"(w[0]), "a"(w[1]), "a"(w[2]), "a"(w[3]), "a"(w[4]));
        }
    }
}

static void read_qacc_l(uint32_t l[5])
{
    asm volatile(
        "rur.qacc_l_0 %0\n rur.qacc_l_1 %1\n rur.qacc_l_2 %2\n"
        "rur.qacc_l_3 %3\n rur.qacc_l_4 %4\n"
        : "=a"(l[0]), "=a"(l[1]), "=a"(l[2]), "=a"(l[3]), "=a"(l[4]));
}

static void test_vsr32_vsl32_sar_bounds(void)
{
    static const int32_t inputs[2][4] = {
        { 0x7fffffff, (int32_t)0x80000000u, 0x12345678, (int32_t)0x87654321u },
        { 0, 1, -1, 0x40000000 },
    };
    static const uint32_t sars[] = { 0, 1, 15, 31, 32, 33, 63, 64 };
    int32_t out[4];

    for (size_t k = 0; k < 2; k++) {
        for (size_t i = 0; i < sizeof(sars) / sizeof(sars[0]); i++) {
            uint32_t sar_in = sars[i];
            uint32_t shift = sar_in & 0x3fu;

            load_q0_q1(inputs[k], inputs[k]);
            asm volatile("wsr.sar %0\n ee.vsr.32 q3, q0" :: "a"(sar_in));
            store_q3(out);
            for (int lane = 0; lane < 4; lane++) {
                int32_t exp = shift < 32u ? (inputs[k][lane] >> shift) : 0;
                TEST_ASSERT_EQUAL_INT32(exp, out[lane]);
            }

            load_q0_q1(inputs[k], inputs[k]);
            asm volatile("wsr.sar %0\n ee.vsl.32 q3, q0" :: "a"(sar_in));
            store_q3(out);
            for (int lane = 0; lane < 4; lane++) {
                int32_t exp;
                if (shift < 32u) {
                    exp = (int32_t)((uint32_t)inputs[k][lane] << shift);
                } else {
                    exp = inputs[k][lane] < 0 ? INT32_MIN : INT32_MAX;
                }
                TEST_ASSERT_EQUAL_INT32(exp, out[lane]);
            }
        }
    }

    /* ssl sets SAR = 32 - (a & 31); ee.vsr.32/ee.vsl.32 read SAR directly. */
    static const uint32_t ssl_args[] = { 0, 5, 31 };
    for (size_t i = 0; i < sizeof(ssl_args) / sizeof(ssl_args[0]); i++) {
        uint32_t a = ssl_args[i];
        uint32_t shift = 32u - (a & 0x1fu);

        load_q0_q1(inputs[0], inputs[0]);
        asm volatile("ssl %0\n ee.vsr.32 q3, q0" :: "a"(a));
        store_q3(out);
        for (int lane = 0; lane < 4; lane++) {
            int32_t exp = shift < 32u ? (inputs[0][lane] >> shift) : 0;
            TEST_ASSERT_EQUAL_INT32(exp, out[lane]);
        }

        load_q0_q1(inputs[0], inputs[0]);
        asm volatile("ssl %0\n ee.vsl.32 q3, q0" :: "a"(a));
        store_q3(out);
        for (int lane = 0; lane < 4; lane++) {
            int32_t exp = shift < 32u
                ? (int32_t)((uint32_t)inputs[0][lane] << shift)
                : (inputs[0][lane] < 0 ? INT32_MIN : INT32_MAX);
            TEST_ASSERT_EQUAL_INT32(exp, out[lane]);
        }
    }
}

static void test_vmul_cmul_shift_and_sat(void)
{
    static const int8_t s8a[16] = {
        -128, 127, -128, -1, 3, -3, 100, -100,
        127, -128, 1, -1, 16, -16, 7, -7
    };
    static const int8_t s8b[16] = {
        -128, 127, 127, 1, 1, 1, 2, 2,
        2, 1, 1, -1, 2, 2, 1, 1
    };
    static const uint8_t u8a[16] = {
        255, 200, 128, 127, 1, 3, 7, 16,
        255, 0, 100, 15, 254, 129, 2, 1
    };
    static const uint8_t u8b[16] = {
        255, 2, 2, 2, 1, 1, 1, 2,
        1, 0, 3, 17, 2, 2, 1, 3
    };
    static const int16_t s16a[8] = {
        -32768, 32767, -32768, -1, 3, -3, 20000, -32768
    };
    static const int16_t s16b[8] = {
        -32768, 32767, 32767, 1, 1, 1, 2, 1
    };
    static const uint16_t u16a[8] = {
        65535, 40000, 32768, 32767, 1, 3, 7, 65535
    };
    static const uint16_t u16b[8] = {
        65535, 2, 2, 2, 1, 1, 1, 1
    };
    static const uint32_t sars[] = { 0, 1, 7, 15, 16, 31, 32, 63 };

    int8_t o8[16];
    uint8_t ou8[16];
    int16_t o16[8];
    uint16_t ou16[8];

    for (size_t si = 0; si < sizeof(sars) / sizeof(sars[0]); si++) {
        uint32_t s = sars[si];

        load_q0_q1(s8a, s8b);
        asm volatile("wsr.sar %0\n ee.vmul.s8 q3, q0, q1" :: "a"(s));
        store_q3(o8);
        for (int i = 0; i < 16; i++) {
            int32_t p = (int32_t)s8a[i] * (int32_t)s8b[i];
            int8_t exp = s < 16u ? (int8_t)(p >> s) : 0;
            TEST_ASSERT_EQUAL_INT8(exp, o8[i]);
        }

        load_q0_q1(u8a, u8b);
        asm volatile("wsr.sar %0\n ee.vmul.u8 q3, q0, q1" :: "a"(s));
        store_q3(ou8);
        for (int i = 0; i < 16; i++) {
            uint32_t p = (uint32_t)u8a[i] * (uint32_t)u8b[i];
            uint8_t exp = s < 16u ? (uint8_t)(p >> s) : 0;
            TEST_ASSERT_EQUAL_UINT8(exp, ou8[i]);
        }

        load_q0_q1(s16a, s16b);
        asm volatile("wsr.sar %0\n ee.vmul.s16 q3, q0, q1" :: "a"(s));
        store_q3(o16);
        for (int i = 0; i < 8; i++) {
            int32_t p = (int32_t)s16a[i] * (int32_t)s16b[i];
            int16_t exp = s < 32u ? (int16_t)(p >> s) : 0;
            TEST_ASSERT_EQUAL_INT16(exp, o16[i]);
        }

        load_q0_q1(u16a, u16b);
        asm volatile("wsr.sar %0\n ee.vmul.u16 q3, q0, q1" :: "a"(s));
        store_q3(ou16);
        for (int i = 0; i < 8; i++) {
            uint32_t p = (uint32_t)u16a[i] * (uint32_t)u16b[i];
            uint16_t exp = s < 32u ? (uint16_t)(p >> s) : 0;
            TEST_ASSERT_EQUAL_UINT16(exp, ou16[i]);
        }
    }

    /* ssl before ee.vmul.s16: a=25 -> SAR=7 */
    load_q0_q1(s16a, s16b);
    asm volatile("ssl %0\n ee.vmul.s16 q3, q0, q1" :: "a"(25u));
    store_q3(o16);
    for (int i = 0; i < 8; i++) {
        int32_t p = (int32_t)s16a[i] * (int32_t)s16b[i];
        TEST_ASSERT_EQUAL_INT16((int16_t)(p >> 7), o16[i]);
    }

    /* ee.cmul.s16: +2^31 saturation, SAR >= 32 zero, ssl, aliasing */
    static const int16_t cm_a[8] = { -32768, -32768, 3, -3, 2, 3, 4, 5 };
    static const int16_t cm_b[8] = { -32768, -32768, 1,  0, 7, 11, 13, 17 };
    load_q0_q1(cm_a, cm_b);
    asm volatile("wsr.sar %0\n ee.cmul.s16 q3, q0, q1, 0" :: "a"(16u));
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(0, o16[0]);
    TEST_ASSERT_EQUAL_INT16(32767, o16[1]); /* saturated 0x7fffffff >> 16 */
    TEST_ASSERT_EQUAL_INT16(0, o16[2]);
    TEST_ASSERT_EQUAL_INT16(-1, o16[3]);    /* -3 >> 16 */

    asm volatile("wsr.sar %0\n ee.cmul.s16 q3, q0, q1, 0" :: "a"(32u));
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(0, o16[0]);
    TEST_ASSERT_EQUAL_INT16(0, o16[1]);
    TEST_ASSERT_EQUAL_INT16(0, o16[2]);
    TEST_ASSERT_EQUAL_INT16(0, o16[3]);

    asm volatile("ssl %0\n ee.cmul.s16 q3, q0, q1, 0" :: "a"(16u)); /* SAR=16 */
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(32767, o16[1]);

    /* qz == qx aliasing */
    load_q0_q1(cm_a + 4, cm_b + 4);
    asm volatile("wsr.sar %0\n ee.cmul.s16 q0, q0, q1, 0" :: "a"(0u));
    uint8_t *p = aligned_out;
    asm volatile("ee.vst.128.ip q0, %0, 0" : "+a"(p) :: "memory");
    memcpy(o16, aligned_out, 16);
    TEST_ASSERT_EQUAL_INT16(-19, o16[0]);
    TEST_ASSERT_EQUAL_INT16(43, o16[1]);
    TEST_ASSERT_EQUAL_INT16(-33, o16[2]);
    TEST_ASSERT_EQUAL_INT16(133, o16[3]);
}

static void test_vrelu_vprelu_shift_and_coeff(void)
{
    static const int8_t in8[16] = {
        0, 1, 127, -1, -2, -3, -127, -128,
        5, -5, -16, -50, -100, 10, -10, -128
    };
    static const int8_t slope8[16] = {
        5, 5, 5, 1, 1, 1, 1, -1,
        5, -2, 2, -2, 2, 5, 3, -128
    };
    static const int16_t in16[8] = {
        0, 1, 32767, -1, -3, -32767, -32768, -1000
    };
    static const int16_t slope16[8] = { 5, 5, 5, 1, 1, 1, -1, -32768 };
    static const uint32_t axs[] = {
        0x0000007fu, 0x00000080u, 0x000000ffu, 0x00000100u,
        0x00010001u, 0x7fffffffu, 0x80000000u
    };
    static const uint32_t ays[] = {
        0, 1, 7, 15, 16, 31, 32, 33, 63, 64, 0x80000000u, 0xffffffffu
    };
    int8_t o8[16];
    int16_t o16[8];

    /* Coefficient width masking on ee.vrelu.s8 and ee.vrelu.s16 */
    for (size_t i = 0; i < sizeof(axs) / sizeof(axs[0]); i++) {
        uint32_t ax = axs[i];
        int32_t c8 = (int8_t)ax;
        int32_t c16 = (int16_t)ax;

        load_q0_q1(in8, in8);
        asm volatile("ee.vrelu.s8 q0, %0, %1" :: "a"(ax), "a"(0u));
        uint8_t *p = aligned_out;
        asm volatile("ee.vst.128.ip q0, %0, 0" : "+a"(p) :: "memory");
        memcpy(o8, aligned_out, 16);
        for (int lane = 0; lane < 16; lane++) {
            int8_t exp = in8[lane] <= 0
                ? (int8_t)((int32_t)in8[lane] * c8)
                : in8[lane];
            TEST_ASSERT_EQUAL_INT8(exp, o8[lane]);
        }

        load_q0_q1(in16, in16);
        asm volatile("ee.vrelu.s16 q0, %0, %1" :: "a"(ax), "a"(0u));
        p = aligned_out;
        asm volatile("ee.vst.128.ip q0, %0, 0" : "+a"(p) :: "memory");
        memcpy(o16, aligned_out, 16);
        for (int lane = 0; lane < 8; lane++) {
            int16_t exp = in16[lane] <= 0
                ? (int16_t)((int32_t)in16[lane] * c16)
                : in16[lane];
            TEST_ASSERT_EQUAL_INT16(exp, o16[lane]);
        }
    }

    /* Shift width masking (5-bit for s8, 6-bit for s16) and >=width zeroing */
    for (size_t i = 0; i < sizeof(ays) / sizeof(ays[0]); i++) {
        uint32_t ay = ays[i];
        uint32_t sh8 = ay & 0x1fu;
        uint32_t sh16 = ay & 0x3fu;

        load_q0_q1(in8, in8);
        asm volatile("ee.vrelu.s8 q0, %0, %1" :: "a"(127u), "a"(ay));
        uint8_t *p = aligned_out;
        asm volatile("ee.vst.128.ip q0, %0, 0" : "+a"(p) :: "memory");
        memcpy(o8, aligned_out, 16);
        for (int lane = 0; lane < 16; lane++) {
            int8_t exp = in8[lane];
            if (exp <= 0) {
                int32_t prod = (int32_t)exp * 127;
                exp = sh8 < 16u ? (int8_t)(prod >> sh8) : 0;
            }
            TEST_ASSERT_EQUAL_INT8(exp, o8[lane]);
        }

        load_q0_q1(in16, in16);
        asm volatile("ee.vrelu.s16 q0, %0, %1" :: "a"(32767u), "a"(ay));
        p = aligned_out;
        asm volatile("ee.vst.128.ip q0, %0, 0" : "+a"(p) :: "memory");
        memcpy(o16, aligned_out, 16);
        for (int lane = 0; lane < 8; lane++) {
            int16_t exp = in16[lane];
            if (exp <= 0) {
                int32_t prod = (int32_t)exp * 32767;
                exp = sh16 < 32u ? (int16_t)(prod >> sh16) : 0;
            }
            TEST_ASSERT_EQUAL_INT16(exp, o16[lane]);
        }

        load_q0_q1(in8, slope8);
        asm volatile("ee.vprelu.s8 q3, q0, q1, %0" :: "a"(ay));
        store_q3(o8);
        for (int lane = 0; lane < 16; lane++) {
            int8_t exp = in8[lane];
            if (exp <= 0) {
                int32_t prod = (int32_t)in8[lane] * (int32_t)slope8[lane];
                exp = sh8 < 16u ? (int8_t)(prod >> sh8) : 0;
            }
            TEST_ASSERT_EQUAL_INT8(exp, o8[lane]);
        }

        load_q0_q1(in16, slope16);
        asm volatile("ee.vprelu.s16 q3, q0, q1, %0" :: "a"(ay));
        store_q3(o16);
        for (int lane = 0; lane < 8; lane++) {
            int16_t exp = in16[lane];
            if (exp <= 0) {
                int32_t prod = (int32_t)in16[lane] * (int32_t)slope16[lane];
                exp = sh16 < 32u ? (int16_t)(prod >> sh16) : 0;
            }
            TEST_ASSERT_EQUAL_INT16(exp, o16[lane]);
        }
    }
}

static int32_t sextract20(uint32_t v)
{
    v &= 0xfffffu;
    return (v & 0x80000u) ? (int32_t)(v | 0xfff00000u) : (int32_t)v;
}

static int64_t sextract40(uint64_t v)
{
    v &= 0xffffffffffULL;
    return (v & 0x8000000000ULL)
        ? (int64_t)(v | 0xffffff0000000000ULL)
        : (int64_t)v;
}

static int64_t clamp_i64(int64_t v, int64_t lo, int64_t hi)
{
    if (v > hi) {
        return hi;
    }
    if (v < lo) {
        return lo;
    }
    return v;
}

static void test_srcmb_qacc_shift_and_sel2(void)
{
    static const int32_t l20[8] = { 0, 1, 3, 127, 128, 255, 0x7ffff, -1 };
    static const int32_t h20[8] = {
        -3, -127, -128, -129, -256, -0x7ffff, -0x80000, 0x40000
    };
    static const int64_t l40[4] = { 0, 3, 32767, 32768 };
    static const int64_t h40[4] = {
        0x7fffffffffLL, -3, -32768, -0x8000000000LL
    };
    static const uint32_t shifts[] = {
        0, 1, 7, 15, 19, 20, 31, 32, 33, 39, 40, 63, 64,
        0x80000u, 0x100000u, 0x7fffffc0u, 0x80000000u, 0xffffffc0u, 0xffffffffu
    };
    int8_t o8[16];
    int16_t o16[8];
    uint32_t ql[5];

    for (int sel = 0; sel < 2; sel++) {
        for (size_t si = 0; si < sizeof(shifts) / sizeof(shifts[0]); si++) {
            uint32_t a0 = shifts[si];
            uint32_t sh8 = a0 & 0x1fu;
            int32_t rnd8 = sextract20(((a0 & 0x80000000u) >> 12) |
                                      ((a0 >> 1) & 0x7ffffu));

            set_qacc20(l20, h20);
            if (sel == 0) {
                asm volatile("ee.srcmb.s8.qacc q3, %0, 0" :: "a"(a0));
            } else {
                asm volatile("ee.srcmb.s8.qacc q3, %0, 1" :: "a"(a0));
            }
            store_q3(o8);
            for (int i = 0; i < 8; i++) {
                int32_t vl = l20[i];
                int32_t vh = h20[i];
                if (sel) {
                    vl = sextract20((uint32_t)(vl >= 0 ? vl + rnd8
                                                       : vl - rnd8));
                    vh = sextract20((uint32_t)(vh >= 0 ? vh + rnd8
                                                       : vh - rnd8));
                }
                vl = sh8 < 20u ? (vl >> sh8) : 0;
                vh = sh8 < 20u ? (vh >> sh8) : 0;
                TEST_ASSERT_EQUAL_INT8((int8_t)clamp_i64(vl, INT8_MIN,
                                                         INT8_MAX), o8[i]);
                TEST_ASSERT_EQUAL_INT8((int8_t)clamp_i64(vh, INT8_MIN,
                                                         INT8_MAX), o8[i + 8]);
            }
            if (a0 == 20u) {
                read_qacc_l(ql);
                for (int w = 0; w < 5; w++) {
                    TEST_ASSERT_EQUAL_UINT32(0u, ql[w]);
                }
            }

            uint32_t sh16 = a0 & 0x3fu;
            int64_t rnd16 = (int64_t)((int32_t)a0 >> 1);
            set_qacc40(l40, h40);
            if (sel == 0) {
                asm volatile("ee.srcmb.s16.qacc q3, %0, 0" :: "a"(a0));
            } else {
                asm volatile("ee.srcmb.s16.qacc q3, %0, 1" :: "a"(a0));
            }
            store_q3(o16);
            for (int i = 0; i < 4; i++) {
                int64_t vl = l40[i];
                int64_t vh = h40[i];
                if (sel) {
                    vl = sextract40((uint64_t)(vl >= 0 ? vl + rnd16
                                                       : vl - rnd16));
                    vh = sextract40((uint64_t)(vh >= 0 ? vh + rnd16
                                                       : vh - rnd16));
                }
                vl = sh16 < 40u ? (vl >> sh16) : 0;
                vh = sh16 < 40u ? (vh >> sh16) : 0;
                TEST_ASSERT_EQUAL_INT16((int16_t)clamp_i64(vl, INT16_MIN,
                                                           INT16_MAX), o16[i]);
                TEST_ASSERT_EQUAL_INT16((int16_t)clamp_i64(vh, INT16_MIN,
                                                           INT16_MAX),
                                        o16[i + 4]);
            }
            if (a0 == 40u) {
                read_qacc_l(ql);
                for (int w = 0; w < 5; w++) {
                    TEST_ASSERT_EQUAL_UINT32(0u, ql[w]);
                }
            }
        }
    }
}

static void test_srs_accx_shift_sat_and_sel2(void)
{
    /* wur.accx_1 masks to 8 bits and rur.accx_1 zero-extends. */
    uint32_t r0 = 0, r1 = 0;
    asm volatile("wur.accx_0 %2\n wur.accx_1 %3\n rur.accx_0 %0\n rur.accx_1 %1"
                 : "=a"(r0), "=a"(r1) : "a"(0x12345678u), "a"(0xabcdef80u));
    TEST_ASSERT_EQUAL_UINT32(0x12345678u, r0);
    TEST_ASSERT_EQUAL_UINT32(0x00000080u, r1);

    static const uint64_t vals[] = {
        0x0000000000ULL,
        0x0000000003ULL,
        0x007fffffffULL,
        0x0080000000ULL,
        0x7fffffffffULL,
        0xffffffffffULL,
        0xff80000000ULL,
        0xff7fffffffULL,
        0x8000000000ULL,
    };
    static const uint32_t shifts[] = {
        0, 1, 7, 15, 31, 32, 39, 40, 63, 64,
        0x7fffffc0u, 0x80000000u, 0xffffffc0u, 0xffffffffu
    };

    for (int sel = 0; sel < 2; sel++) {
        for (size_t vi = 0; vi < sizeof(vals) / sizeof(vals[0]); vi++) {
            uint32_t lo = (uint32_t)(vals[vi] & 0xffffffffu);
            uint32_t hi = (uint32_t)((vals[vi] >> 32) & 0xffu);
            for (size_t si = 0; si < sizeof(shifts) / sizeof(shifts[0]); si++) {
                uint32_t as = shifts[si];
                uint32_t sh = as & 0x3fu;
                uint32_t res = 0;
                int64_t exp = sextract40(vals[vi]);

                if (sel) {
                    int64_t rnd = (int64_t)((int32_t)as >> 1);
                    exp = sextract40((uint64_t)(exp >= 0 ? exp + rnd
                                                         : exp - rnd));
                }
                exp = sh < 40u ? (exp >> sh) : 0;
                uint64_t exp_accx = (uint64_t)exp & 0xffffffffffULL;
                uint32_t exp_res = (uint32_t)(int32_t)clamp_i64(exp, INT32_MIN,
                                                                INT32_MAX);

                asm volatile("wur.accx_0 %0\n wur.accx_1 %1"
                             :: "a"(lo), "a"(hi));
                if (sel == 0) {
                    asm volatile("ee.srs.accx %0, %1, 0" : "=a"(res) : "a"(as));
                } else {
                    asm volatile("ee.srs.accx %0, %1, 1" : "=a"(res) : "a"(as));
                }
                asm volatile("rur.accx_0 %0\n rur.accx_1 %1"
                             : "=a"(r0), "=a"(r1));

                TEST_ASSERT_EQUAL_UINT32(exp_res, res);
                TEST_ASSERT_EQUAL_UINT32((uint32_t)(exp_accx & 0xffffffffu),
                                         r0);
                TEST_ASSERT_EQUAL_UINT32((uint32_t)((exp_accx >> 32) & 0xffu),
                                         r1);
            }
        }
    }
}

static void test_vadds_vsubs_vmulas_and_fft_semantics(void)
{
    /* vadds/vsubs negative saturation at INT*_MIN */
    static const int8_t a8[16] = { -128, -128, 127, 0, -128, 127 };
    static const int8_t b8[16] = {   -1,    0,   1, -128, 1, -1 };
    int8_t o8[16];
    load_q0_q1(a8, b8);
    asm volatile("ee.vadds.s8 q3, q0, q1");
    store_q3(o8);
    TEST_ASSERT_EQUAL_INT8(-128, o8[0]);
    TEST_ASSERT_EQUAL_INT8(-128, o8[1]);
    TEST_ASSERT_EQUAL_INT8(127, o8[2]);
    TEST_ASSERT_EQUAL_INT8(-128, o8[3]);
    asm volatile("ee.vsubs.s8 q3, q0, q1");
    store_q3(o8);
    TEST_ASSERT_EQUAL_INT8(-128, o8[1]);
    TEST_ASSERT_EQUAL_INT8(127, o8[3]);
    TEST_ASSERT_EQUAL_INT8(-128, o8[4]);

    static const int16_t a16[8] = {
        -32768, -32768, 32767, 0, -32768, 32767, 0, 0
    };
    static const int16_t b16[8] = {
        -1, 0, 1, -32768, 1, -1, 0, 0
    };
    int16_t o16[8];
    load_q0_q1(a16, b16);
    asm volatile("ee.vadds.s16 q3, q0, q1");
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(-32768, o16[0]);
    TEST_ASSERT_EQUAL_INT16(-32768, o16[1]);
    TEST_ASSERT_EQUAL_INT16(32767, o16[2]);
    asm volatile("ee.vsubs.s16 q3, q0, q1");
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(-32768, o16[1]);
    TEST_ASSERT_EQUAL_INT16(32767, o16[3]);
    TEST_ASSERT_EQUAL_INT16(-32768, o16[4]);

    static const int32_t a32[4] = { INT32_MIN, INT32_MIN, INT32_MAX, 0 };
    static const int32_t b32[4] = { -1, 0, 1, INT32_MIN };
    int32_t o32[4];
    load_q0_q1(a32, b32);
    asm volatile("ee.vadds.s32 q3, q0, q1");
    store_q3(o32);
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, o32[0]);
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, o32[1]);
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, o32[2]);
    asm volatile("ee.vsubs.s32 q3, q0, q1");
    store_q3(o32);
    TEST_ASSERT_EQUAL_INT32(INT32_MIN, o32[1]);
    TEST_ASSERT_EQUAL_INT32(INT32_MAX, o32[3]);

    /* vmulas ACCX sign extension & 40-bit min saturation */
    uint32_t r0 = 0, r1 = 0;
    static const int8_t ones8[16] = { 1 };
    static const int8_t neg8[16] = { -1 };
    load_q0_q1(ones8, ones8);
    asm volatile("wur.accx_0 %0\n wur.accx_1 %1\n ee.vmulas.s8.accx q0, q1"
                 :: "a"(0xfffffffeu), "a"(0xffu));
    asm volatile("rur.accx_0 %0\n rur.accx_1 %1" : "=a"(r0), "=a"(r1));
    TEST_ASSERT_EQUAL_UINT32(0xffffffffu, r0);
    TEST_ASSERT_EQUAL_UINT32(0x000000ffu, r1);

    load_q0_q1(ones8, neg8);
    asm volatile("wur.accx_0 %0\n wur.accx_1 %1\n ee.vmulas.s8.accx q0, q1"
                 :: "a"(0x00000000u), "a"(0x80u));
    asm volatile("rur.accx_0 %0\n rur.accx_1 %1" : "=a"(r0), "=a"(r1));
    TEST_ASSERT_EQUAL_UINT32(0x00000000u, r0);
    TEST_ASSERT_EQUAL_UINT32(0x00000080u, r1);

    /* vmulas QACC unsigned 20/40-bit saturation and signed min saturation */
    uint32_t ql[5];
    static const int32_t ql20_init[8] = {
        0x7ffff, -0x80000, 0x80000, 0xfffff, 0, 0, 0, 0
    };
    static const int32_t qh20_zero[8] = { 0 };
    static const uint8_t u255[16] = {
        255, 255, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255, 255, 255, 255, 255
    };
    set_qacc20(ql20_init, qh20_zero);
    load_q0_q1(u255, u255);
    asm volatile("ee.vmulas.u8.qacc q0, q1");
    read_qacc_l(ql);
    TEST_ASSERT_EQUAL_UINT32(0xe018fe00u, ql[0]);
    TEST_ASSERT_EQUAL_UINT32(0xf8fe018fu, ql[1]);
    TEST_ASSERT_EQUAL_UINT32(0xfe01ffffu, ql[2]);

    static const int8_t qs_a[16] = { 1, -1, 1, 1 };
    static const int8_t qs_b[16] = { 1,  1, 1, 1 };
    set_qacc20(ql20_init, qh20_zero);
    load_q0_q1(qs_a, qs_b);
    asm volatile("ee.vmulas.s8.qacc q0, q1");
    read_qacc_l(ql);
    TEST_ASSERT_EQUAL_UINT32(0x0007ffffu, ql[0]);
    TEST_ASSERT_EQUAL_UINT32(0x08000180u, ql[1]);

    static const int64_t ql40_init[4] = {
        0x7fffffffffLL, -0x8000000000LL, 0x8000000000LL, 0xffffffffffLL
    };
    static const int64_t qh40_zero[4] = { 0 };
    static const uint16_t u16_max[8] = {
        65535, 65535, 65535, 65535, 0, 0, 0, 0
    };
    set_qacc40(ql40_init, qh40_zero);
    load_q0_q1(u16_max, u16_max);
    asm volatile("ee.vmulas.u16.qacc q0, q1");
    read_qacc_l(ql);
    TEST_ASSERT_EQUAL_UINT32(0xfffe0000u, ql[0]);
    TEST_ASSERT_EQUAL_UINT32(0xfe000180u, ql[1]);
    TEST_ASSERT_EQUAL_UINT32(0x000180ffu, ql[2]);
    TEST_ASSERT_EQUAL_UINT32(0xff80fffeu, ql[3]);
    TEST_ASSERT_EQUAL_UINT32(0xffffffffu, ql[4]);

    /* ee.fft.vst.r32.decp arithmetic right shift */
    static const uint32_t fv_in[4] = {
        0x80000000u, 0x7fffffffu, 0xfffffffdu, 3u
    };
    uint32_t fv_out[4];
    load_q0_q1(fv_in, fv_in);
    uint8_t *p = aligned_out;
    asm volatile("ee.fft.vst.r32.decp q0, %0, 1" : "+a"(p) :: "memory");
    memcpy(fv_out, aligned_out, 16);
    TEST_ASSERT_EQUAL_UINT32(0x00000001u, fv_out[0]);
    TEST_ASSERT_EQUAL_UINT32(0xfffffffeu, fv_out[1]);
    TEST_ASSERT_EQUAL_UINT32(0x3fffffffu, fv_out[2]);
    TEST_ASSERT_EQUAL_UINT32(0xc0000000u, fv_out[3]);

    /* ee.fft.r2bf.s16.st.incp 16-bit wrap before shift and qa0==qx aliasing */
    static const int16_t bf_x[8] = { -32768, 32767, -3, 3, 10, 20, 30, 40 };
    static const int16_t bf_y[8] = { -32768, 32767, -1, 1,  1,  2,  3,  4 };
    load_q0_q1(bf_x, bf_y);
    p = aligned_out;
    asm volatile("ee.fft.r2bf.s16.st.incp q0, q0, q1, %0, 1"
                 : "+a"(p) :: "memory");
    memcpy(o16, aligned_out, 16);
    TEST_ASSERT_EQUAL_INT16(0, o16[0]);
    TEST_ASSERT_EQUAL_INT16(-1, o16[1]);
    TEST_ASSERT_EQUAL_INT16(-2, o16[2]);
    TEST_ASSERT_EQUAL_INT16(2, o16[3]);
    TEST_ASSERT_EQUAL_INT16(5, o16[4]);
    TEST_ASSERT_EQUAL_INT16(11, o16[5]);
    TEST_ASSERT_EQUAL_INT16(16, o16[6]);
    TEST_ASSERT_EQUAL_INT16(22, o16[7]);

    /* ee.fft.cmul.s16.* and ee.fft.ams.s16.* 32-bit wrap and SAR >= 32 */
    static const int16_t fc_x[8] = {
        -32768, -32768, -32768, -32768, 0, 0, 0, 0
    };
    static const int16_t fc_z[8] = { 0 };
    uint32_t ad = 0;
    load_q0_q1(fc_x, fc_x);
    p = aligned_in;
    asm volatile("ee.zero.q q3\n wsr.sar %1\n"
                 "ee.fft.cmul.s16.ld.xp q2, %0, %2, q3, q0, q1, 0"
                 : "+a"(p) : "a"(31u), "a"(ad) : "memory");
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(-1, o16[0]);

    p = aligned_in;
    asm volatile("ee.zero.q q3\n wsr.sar %1\n"
                 "ee.fft.cmul.s16.ld.xp q2, %0, %2, q3, q0, q1, 0"
                 : "+a"(p) : "a"(32u), "a"(ad) : "memory");
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(0, o16[0]);

    p = aligned_out;
    asm volatile("ee.zero.q q2\n wsr.sar %1\n"
                 "ee.fft.cmul.s16.st.xp q0, q1, q2, %0, %2, 0, 0, 0"
                 : "+a"(p) : "a"(31u), "a"(ad) : "memory");
    memcpy(o16, aligned_out, 16);
    TEST_ASSERT_EQUAL_INT16(-1, o16[6]);

    p = aligned_out;
    asm volatile("ee.zero.q q2\n wsr.sar %1\n"
                 "ee.fft.cmul.s16.st.xp q0, q1, q2, %0, %2, 0, 0, 0"
                 : "+a"(p) : "a"(32u), "a"(ad) : "memory");
    memcpy(o16, aligned_out, 16);
    TEST_ASSERT_EQUAL_INT16(0, o16[6]);

    load_q0_q1(fc_x, fc_z);
    p = aligned_in;
    asm volatile("ee.vld.128.ip q2, %0, 0" : "+a"(p) :: "memory");
    p = aligned_in;
    asm volatile("ee.zero.q q3\n ee.zero.q q4\n wsr.sar %1\n"
                 "ee.fft.ams.s16.ld.incp q5, %0, q3, q4, q0, q1, q2, 1"
                 : "+a"(p) : "a"(31u) : "memory");
    store_q3(o16);
    /* (-32768) + ((int32_t)0x80000000 >> 31) = 32767 */
    TEST_ASSERT_EQUAL_INT16(32767, o16[2]);

    p = aligned_in;
    asm volatile("ee.zero.q q3\n ee.zero.q q4\n wsr.sar %1\n"
                 "ee.fft.ams.s16.ld.incp q5, %0, q3, q4, q0, q1, q2, 1"
                 : "+a"(p) : "a"(32u) : "memory");
    store_q3(o16);
    TEST_ASSERT_EQUAL_INT16(-32768, o16[2]);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_slcxxp_srcxxp_bounds);
    RUN_TEST(test_sar_byte_width_and_consumers);
    RUN_TEST(test_fft_bit_width_and_bitrev);
    RUN_TEST(test_bitrev_order_mapping);
    RUN_TEST(test_vsr32_vsl32_sar_bounds);
    RUN_TEST(test_vmul_cmul_shift_and_sat);
    RUN_TEST(test_vrelu_vprelu_shift_and_coeff);
    RUN_TEST(test_srcmb_qacc_shift_and_sel2);
    RUN_TEST(test_srs_accx_shift_sat_and_sel2);
    RUN_TEST(test_vadds_vsubs_vmulas_and_fft_semantics);
    UNITY_END();
    fflush(stdout);
}
