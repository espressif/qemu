/*
idf-build-file:
  dependencies:
    - unity
*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#if defined(__riscv) && !SOC_INT_CLIC_SUPPORTED

#include "esp_cpu.h"
#include "esp_intr_alloc.h"
#include "esp_rom_sys.h"
#include "riscv/csr.h"
#include "soc/interrupt_reg.h"
#include "soc/soc.h"
#include "soc/system_intr.h"
#include "soc/system_reg.h"

#ifdef SOC_INT_PLIC_SUPPORTED
#include "soc/intpri_reg.h"
#include "soc/plic_reg.h"
#define INTC_EIP_REG      PLIC_EMIP_STATUS_REG
#define INTC_EDGE_SRC_REG INTPRI_CPU_INTR_FROM_CPU_2_REG
#else
#define INTC_EIP_REG      INTERRUPT_CORE0_CPU_INT_EIP_STATUS_REG
#define INTC_EDGE_SRC_REG SYSTEM_CPU_INTR_FROM_CPU_2_REG
#endif

#define INTC_EN_REG       INTERRUPT_CORE0_CPU_INT_ENABLE_REG
#define INTC_TYPE_REG     INTERRUPT_CORE0_CPU_INT_TYPE_REG
#define INTC_CLR_REG      INTERRUPT_CORE0_CPU_INT_CLEAR_REG
#define INTC_THR_REG      INTERRUPT_CURRENT_CORE_INT_THRESH_REG

#define EDGE_ISR_CAP 5

static volatile int s_isr_count;
static volatile int s_isr_intno;
static volatile int s_isr_mode;

enum {
    ISR_MODE_ACK = 0,
    ISR_MODE_NOACK_UNTIL_CAP,
    ISR_MODE_HOLD_CLR_HIGH,
    ISR_MODE_REEDGE_AFTER_ACK,
    ISR_MODE_DROP_SRC_ONLY,
};

static void set_edge_source(uint32_t val)
{
    REG_WRITE(INTC_EDGE_SRC_REG, val);
    (void)REG_READ(INTC_EDGE_SRC_REG);
    esp_rom_delay_us(2);
}

static int read_eip_bit(int line)
{
    return (int)((REG_READ(INTC_EIP_REG) >> line) & 1u);
}

static void flush_unclaimed(int line)
{
    REG_CLR_BIT(INTC_EN_REG, BIT(line));
    REG_SET_BIT(INTC_CLR_REG, BIT(line));
    REG_CLR_BIT(INTC_CLR_REG, BIT(line));
    REG_SET_BIT(INTC_EN_REG, BIT(line));
    esp_rom_delay_us(2);
}

static void IRAM_ATTR edge_isr(void *arg)
{
    (void)arg;
    int line = s_isr_intno;
    s_isr_count++;

    switch (s_isr_mode) {
    case ISR_MODE_ACK:
        esp_cpu_intr_edge_ack(line);
        break;
    case ISR_MODE_NOACK_UNTIL_CAP:
        REG_WRITE(INTC_EDGE_SRC_REG, 0);
        if (s_isr_count >= EDGE_ISR_CAP) {
            esp_cpu_intr_edge_ack(line);
        }
        break;
    case ISR_MODE_HOLD_CLR_HIGH:
        REG_SET_BIT(INTC_CLR_REG, BIT(line));
        break;
    case ISR_MODE_REEDGE_AFTER_ACK:
        esp_cpu_intr_edge_ack(line);
        if (s_isr_count == 1) {
            REG_WRITE(INTC_EDGE_SRC_REG, 0);
            esp_rom_delay_us(2);
            REG_WRITE(INTC_EDGE_SRC_REG, 1);
            esp_rom_delay_us(2);
            REG_WRITE(INTC_EDGE_SRC_REG, 0);
        }
        break;
    case ISR_MODE_DROP_SRC_ONLY:
        REG_WRITE(INTC_EDGE_SRC_REG, 0);
        break;
    }

    if (s_isr_count >= EDGE_ISR_CAP) {
        REG_WRITE(INTC_EDGE_SRC_REG, 0);
        if (s_isr_mode != ISR_MODE_NOACK_UNTIL_CAP) {
            esp_cpu_intr_edge_ack(line);
            esp_cpu_intr_disable(BIT(line));
        }
    }
}

static void test_intc_edge_fires_once_with_ack(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_ACK;

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(SYS_CPU_INTR_FROM_CPU_2_SOURCE,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    flush_unclaimed(s_isr_intno);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Rising edge fires once even while source remains high */
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);
    TEST_ASSERT_EQUAL_INT(0, read_eip_bit(s_isr_intno));

    /* Dropping and raising again triggers a second ISR */
    set_edge_source(0);
    vTaskDelay(2);
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(2, s_isr_count);

    set_edge_source(0);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

static void test_intc_edge_reenters_without_ack(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_NOACK_UNTIL_CAP;

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(SYS_CPU_INTR_FROM_CPU_2_SOURCE,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    flush_unclaimed(s_isr_intno);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Hardware does not auto-clear: ISR re-enters until acked on entry 5 */
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(EDGE_ISR_CAP, s_isr_count);
    TEST_ASSERT_EQUAL_INT(0, read_eip_bit(s_isr_intno));

    set_edge_source(0);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

static void test_intc_edge_claimed_vs_unclaimed_clear(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);
    s_isr_mode = ISR_MODE_ACK;

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(SYS_CPU_INTR_FROM_CPU_2_SOURCE,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    int line = s_isr_intno;
    flush_unclaimed(line);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Unclaimed CLEAR toggle with EN=1 leaves EIP=1 and still fires on MIE=1 */
    s_isr_count = 0;
    uint32_t mstat = RV_CLEAR_CSR(mstatus, MSTATUS_MIE);
    set_edge_source(1);
    set_edge_source(0);
    TEST_ASSERT_EQUAL_INT(1, read_eip_bit(line));
    esp_cpu_intr_edge_ack(line);
    esp_rom_delay_us(2);
    int eip_after_unclaimed_ack = read_eip_bit(line);
    RV_SET_CSR(mstatus, mstat & MSTATUS_MIE);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, eip_after_unclaimed_ack);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);
    TEST_ASSERT_EQUAL_INT(0, read_eip_bit(line));

    /* Unclaimed flush via EN=0 + CLEAR toggle drops EIP and prevents ISR */
    s_isr_count = 0;
    mstat = RV_CLEAR_CSR(mstatus, MSTATUS_MIE);
    set_edge_source(1);
    set_edge_source(0);
    TEST_ASSERT_EQUAL_INT(1, read_eip_bit(line));
    flush_unclaimed(line);
    int eip_after_flush = read_eip_bit(line);
    RV_SET_CSR(mstatus, mstat & MSTATUS_MIE);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(0, eip_after_flush);
    TEST_ASSERT_EQUAL_INT(0, s_isr_count);

    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

static void test_intc_edge_clr_held_high_and_reedge(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(SYS_CPU_INTR_FROM_CPU_2_SOURCE,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    int line = s_isr_intno;
    flush_unclaimed(line);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Holding CLEAR=1 clears on claim while still latching subsequent edges */
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_HOLD_CLR_HIGH;
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);
    set_edge_source(0);
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(2, s_isr_count);
    REG_CLR_BIT(INTC_CLR_REG, BIT(line));
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(2, s_isr_count);
    set_edge_source(0);

    /* A rising edge triggered inside the ISR after ack fires a second ISR */
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_REEDGE_AFTER_ACK;
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(2, s_isr_count);
    set_edge_source(0);

    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

static void test_intc_edge_threshold_and_level_clear(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(SYS_CPU_INTR_FROM_CPU_2_SOURCE,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    int line = s_isr_intno;
    flush_unclaimed(line);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Edge latched while masked by threshold fires once threshold is lowered */
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_ACK;
    uint32_t saved_thr = REG_READ(INTC_THR_REG);
    REG_WRITE(INTC_THR_REG, 2);
    set_edge_source(1);
    set_edge_source(0);
    TEST_ASSERT_EQUAL_INT(0, s_isr_count);
    REG_WRITE(INTC_THR_REG, saved_thr);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);

    /* CLEAR=1 has no effect on level-triggered interrupts */
    s_isr_count = 0;
    s_isr_mode = ISR_MODE_DROP_SRC_ONLY;
    REG_CLR_BIT(INTC_TYPE_REG, BIT(line));
    REG_SET_BIT(INTC_CLR_REG, BIT(line));
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);
    REG_CLR_BIT(INTC_CLR_REG, BIT(line));
    REG_SET_BIT(INTC_TYPE_REG, BIT(line));
    flush_unclaimed(line);

    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

#endif /* defined(__riscv) && !SOC_INT_CLIC_SUPPORTED */

void app_main(void)
{
    UNITY_BEGIN();
#if defined(__riscv) && !SOC_INT_CLIC_SUPPORTED
    RUN_TEST(test_intc_edge_fires_once_with_ack);
    RUN_TEST(test_intc_edge_reenters_without_ack);
    RUN_TEST(test_intc_edge_claimed_vs_unclaimed_clear);
    RUN_TEST(test_intc_edge_clr_held_high_and_reedge);
    RUN_TEST(test_intc_edge_threshold_and_level_clear);
#endif
    UNITY_END();
    fflush(stdout);
}
