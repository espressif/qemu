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

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_slcxxp_srcxxp_bounds);
    RUN_TEST(test_sar_byte_width_and_consumers);
    RUN_TEST(test_fft_bit_width_and_bitrev);
    RUN_TEST(test_bitrev_order_mapping);
    UNITY_END();
    fflush(stdout);
}
