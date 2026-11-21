/*
idf-build-file:
  dependencies:
    - unity
*/
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#if CONFIG_IDF_TARGET_ESP32S31
/* On ESP32-S31, only HP Core 1 implements PIE (Xespv2p2). */
#define PIE_CORE_ID 1
#else
#define PIE_CORE_ID 0
#endif

static uint32_t run_hwlp_basic(void)
{
    uint32_t acc = 0;
    __asm__ volatile (
        "esp.lp.setupi 0, 7, 1f\n"
        "1:\n"
        "addi %0, %0, 3\n"
        : "+r"(acc)
    );
    return acc;
}

static uint32_t run_hwlp_nested_shared_end(uint32_t outer, uint32_t inner)
{
    uint32_t acc = 0;
    __asm__ volatile (
        "esp.lp.setup 1, %1, 1f\n"
        "esp.lp.setup 0, %2, 1f\n"
        "1:\n"
        "addi %0, %0, 1\n"
        : "+r"(acc)
        : "r"(outer), "r"(inner)
    );
    return acc;
}

typedef struct {
    uint32_t basic;
    uint32_t nested;
    SemaphoreHandle_t done;
} hwlp_out_t;

static void hwlp_task(void *arg)
{
    hwlp_out_t *res = (hwlp_out_t *)arg;
    res->basic = run_hwlp_basic();
    res->nested = run_hwlp_nested_shared_end(4, 5);
    xSemaphoreGive(res->done);
    vTaskDelete(NULL);
}

static void test_hwlp_basic_and_nested(void)
{
    /* Run on both cores */
    for (int core = 0; core < CONFIG_FREERTOS_NUMBER_OF_CORES; core++) {
        hwlp_out_t res = {0, 0, xSemaphoreCreateBinary()};
        TEST_ASSERT_NOT_NULL(res.done);
        TEST_ASSERT_EQUAL(pdPASS,
                          xTaskCreatePinnedToCore(hwlp_task, "hwlp", 3072,
                                                  &res, 5, NULL, core));
        TEST_ASSERT_EQUAL(pdTRUE, xSemaphoreTake(res.done, pdMS_TO_TICKS(5000)));
        vSemaphoreDelete(res.done);
        TEST_ASSERT_EQUAL_UINT32(21, res.basic);
        TEST_ASSERT_EQUAL_UINT32(20, res.nested);
    }
}

typedef struct {
    SemaphoreHandle_t done;
    int8_t add_res[16] __attribute__((aligned(16)));
    int16_t mul_rdn[8] __attribute__((aligned(16)));
    int16_t mul_rne[8] __attribute__((aligned(16)));
    uint32_t sat_hi;
    uint32_t sat_lo;
    uint32_t addx2;
    uint32_t subx4;
} pie_vec_out_t;

static void pie_vector_task(void *arg)
{
    pie_vec_out_t *out = (pie_vec_out_t *)arg;
    static const int8_t a[16] __attribute__((aligned(16))) = {
        1, 2, 30, -30, 10, -10, 50, -50,
        0, 1, 2, 3, 4, 5, 6, 7,
    };
    static const int8_t b[16] __attribute__((aligned(16))) = {
        1, -1, 20, -20, 5, -5, 10, -10,
        1, 1, 1, 1, 1, 1, 1, 1,
    };
    static const int16_t ma[8] __attribute__((aligned(16))) = {
        5, 3, -3, -5, 7, -7, 1, -1,
    };
    static const int16_t mb[8] __attribute__((aligned(16))) = {
        1, 1, 1, 1, 1, 1, 1, 1,
    };

    const int8_t *pa = a;
    const int8_t *pb = b;
    int8_t *pout = out->add_res;
    __asm__ volatile (
        "esp.vld.128.ip q0, %0, 0\n"
        "esp.vld.128.ip q1, %1, 0\n"
        "esp.vadd.s8 q2, q0, q1\n"
        "esp.vst.128.ip q2, %2, 0\n"
        : "+r"(pa), "+r"(pb), "+r"(pout)
        :
        : "memory"
    );

    const int16_t *pma = ma;
    const int16_t *pmb = mb;
    int16_t *prdn = out->mul_rdn;
    uint32_t sar = 1;
    __asm__ volatile (
        "esp.movx.w.sar %3\n"
        "esp.vld.128.ip q0, %0, 0\n"
        "esp.vld.128.ip q1, %1, 0\n"
        "esp.vmul.s16 q2, q0, q1\n"
        "esp.vst.128.ip q2, %2, 0\n"
        : "+r"(pma), "+r"(pmb), "+r"(prdn)
        : "r"(sar)
        : "memory"
    );

#if CONFIG_IDF_TARGET_ESP32S31
    uint32_t sat_hi = 100, sat_lo = (uint32_t)-5, v10 = 10, v50 = 50, v7 = 7;
    __asm__ volatile (
        "esp.sat %0, %4, %5\n"
        "esp.sat %1, %4, %5\n"
        "esp.addx2 %2, %6, %7\n"
        "esp.subx4 %3, %6, %7\n"
        : "+r"(sat_hi), "+r"(sat_lo),
          "=&r"(out->addx2), "=&r"(out->subx4)
        : "r"(v10), "r"(v50), "r"(100), "r"(v7)
    );
    out->sat_hi = sat_hi;
    out->sat_lo = sat_lo;
#endif

    xSemaphoreGive(out->done);
    vTaskDelete(NULL);
}

static void test_pie_vector_and_scalar(void)
{
    static pie_vec_out_t out __attribute__((aligned(16)));
    memset(&out, 0, sizeof(out));
    out.done = xSemaphoreCreateBinary();
    TEST_ASSERT_NOT_NULL(out.done);

    TEST_ASSERT_EQUAL(pdPASS,
                      xTaskCreatePinnedToCore(pie_vector_task, "pie_vec", 4096,
                                              &out, 5, NULL, PIE_CORE_ID));
    TEST_ASSERT_EQUAL(pdTRUE, xSemaphoreTake(out.done, pdMS_TO_TICKS(5000)));
    vSemaphoreDelete(out.done);

    /* esp.vadd.s8: 1+1=2, 2-1=1, 30+20=50, -30-20=-50, 10+5=15, -10-5=-15 */
    TEST_ASSERT_EQUAL_INT8(2, out.add_res[0]);
    TEST_ASSERT_EQUAL_INT8(1, out.add_res[1]);
    TEST_ASSERT_EQUAL_INT8(50, out.add_res[2]);
    TEST_ASSERT_EQUAL_INT8(-50, out.add_res[3]);
    TEST_ASSERT_EQUAL_INT8(15, out.add_res[4]);
    TEST_ASSERT_EQUAL_INT8(-15, out.add_res[5]);

    /* esp.vmul.s16 with sar=1 (trunc/rdn): {5,3,-3,-5}>>1 = {2,1,-2,-3} */
    TEST_ASSERT_EQUAL_INT16(2, out.mul_rdn[0]);
    TEST_ASSERT_EQUAL_INT16(1, out.mul_rdn[1]);
    TEST_ASSERT_EQUAL_INT16(-2, out.mul_rdn[2]);
    TEST_ASSERT_EQUAL_INT16(-3, out.mul_rdn[3]);

#if CONFIG_IDF_TARGET_ESP32S31
    TEST_ASSERT_EQUAL_UINT32(50, out.sat_hi);
    TEST_ASSERT_EQUAL_UINT32(10, out.sat_lo);
    TEST_ASSERT_EQUAL_UINT32(114, out.addx2);
    TEST_ASSERT_EQUAL_UINT32(72, out.subx4);
#endif
}

typedef struct {
    uint8_t fill_byte;
    bool ok;
    SemaphoreHandle_t done;
} pie_ctx_arg_t;

static void pie_ctx_task(void *arg)
{
    pie_ctx_arg_t *ctx = (pie_ctx_arg_t *)arg;
    uint8_t in[16] __attribute__((aligned(16)));
    uint8_t out[16] __attribute__((aligned(16)));
    memset(in, ctx->fill_byte, sizeof(in));

    uint8_t *pin = in;
    __asm__ volatile (
        "esp.vld.128.ip q0, %0, 0\n"
        "esp.vld.128.ip q1, %0, 0\n"
        : "+r"(pin)
        :
        : "memory"
    );

    ctx->ok = true;
    for (int iter = 0; iter < 5; iter++) {
        vTaskDelay(pdMS_TO_TICKS(10));
        uint8_t *pout = out;
        memset(out, 0, sizeof(out));
        __asm__ volatile (
            "esp.vst.128.ip q0, %0, 0\n"
            : "+r"(pout)
            :
            : "memory"
        );
        if (memcmp(in, out, sizeof(in)) != 0) {
            ctx->ok = false;
            break;
        }
    }

    xSemaphoreGive(ctx->done);
    vTaskDelete(NULL);
}

static void test_pie_freertos_context_switch(void)
{
    pie_ctx_arg_t t1 = { .fill_byte = 0xA5, .done = xSemaphoreCreateBinary() };
    pie_ctx_arg_t t2 = { .fill_byte = 0x3C, .done = xSemaphoreCreateBinary() };
    TEST_ASSERT_NOT_NULL(t1.done);
    TEST_ASSERT_NOT_NULL(t2.done);

    TEST_ASSERT_EQUAL(pdPASS,
                      xTaskCreatePinnedToCore(pie_ctx_task, "pie_ctx1", 4096,
                                              &t1, 5, NULL, PIE_CORE_ID));
    TEST_ASSERT_EQUAL(pdPASS,
                      xTaskCreatePinnedToCore(pie_ctx_task, "pie_ctx2", 4096,
                                              &t2, 5, NULL, PIE_CORE_ID));

    TEST_ASSERT_EQUAL(pdTRUE, xSemaphoreTake(t1.done, pdMS_TO_TICKS(5000)));
    TEST_ASSERT_EQUAL(pdTRUE, xSemaphoreTake(t2.done, pdMS_TO_TICKS(5000)));
    vSemaphoreDelete(t1.done);
    vSemaphoreDelete(t2.done);

    TEST_ASSERT_TRUE(t1.ok);
    TEST_ASSERT_TRUE(t2.ok);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hwlp_basic_and_nested);
    RUN_TEST(test_pie_vector_and_scalar);
    RUN_TEST(test_pie_freertos_context_switch);
    UNITY_END();
    fflush(stdout);
}
