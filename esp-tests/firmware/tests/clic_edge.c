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

#if SOC_INT_CLIC_SUPPORTED

#include "esp_cpu.h"
#include "esp_intr_alloc.h"
#include "soc/clic_reg.h"
#include "soc/soc.h"
#include "soc/system_intr.h"
#include "soc/system_reg.h"

#ifdef SYSTEM_CPU_INTR_FROM_CPU_2_REG
#define EDGE_INTR_SRC SYS_CPU_INTR_FROM_CPU_2_SOURCE
#define EDGE_INTR_REG SYSTEM_CPU_INTR_FROM_CPU_2_REG
#else
#include "soc/intpri_reg.h"
#define EDGE_INTR_SRC SYS_CPU_INTR_FROM_CPU_2_SOURCE
#define EDGE_INTR_REG INTPRI_CPU_INTR_FROM_CPU_2_REG
#endif

#define EDGE_ISR_CAP 8

static volatile int s_isr_count;
static volatile uint32_t s_isr_ctrl_at_entry;
static volatile int s_isr_intno;
static volatile bool s_isr_manual_ack;

static void set_edge_source(uint32_t val)
{
    REG_WRITE(EDGE_INTR_REG, val);
    (void)REG_READ(EDGE_INTR_REG);
}

static void IRAM_ATTR edge_isr(void *arg)
{
    (void)arg;
    uint32_t line = (uint32_t)s_isr_intno + CLIC_EXT_INTR_NUM_OFFSET;
    s_isr_ctrl_at_entry = REG_READ(CLIC_INT_CTRL_REG(line));
    s_isr_count++;
    if (s_isr_manual_ack) {
        esp_cpu_intr_edge_ack(s_isr_intno);
    }
    if (s_isr_count >= EDGE_ISR_CAP) {
        REG_WRITE(EDGE_INTR_REG, 0);
        esp_cpu_intr_disable(BIT(s_isr_intno));
    }
}

static void test_clic_edge_fires_once_with_ack(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);
    s_isr_count = 0;
    s_isr_manual_ack = true;

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(EDGE_INTR_SRC,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    esp_cpu_intr_edge_ack(s_isr_intno);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Rising edge fires once even though source stays high */
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);

    /* Dropping and raising again triggers a second ISR */
    set_edge_source(0);
    vTaskDelay(2);
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(2, s_isr_count);

    set_edge_source(0);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

static void test_clic_shv_autoclears_pending(void)
{
    intr_handle_t handle = NULL;
    set_edge_source(0);
    s_isr_count = 0;
    s_isr_ctrl_at_entry = UINT32_MAX;
    s_isr_manual_ack = false;

    TEST_ASSERT_EQUAL(ESP_OK,
                      esp_intr_alloc(EDGE_INTR_SRC,
                                     ESP_INTR_FLAG_EDGE | ESP_INTR_FLAG_IRAM |
                                     ESP_INTR_FLAG_INTRDISABLED,
                                     edge_isr, NULL, &handle));
    s_isr_intno = esp_intr_get_intno(handle);
    uint32_t line = (uint32_t)s_isr_intno + CLIC_EXT_INTR_NUM_OFFSET;

    /* Verify SHV is active, ctl low bits read as 1s, and attr.mode == 3 */
    uint32_t ctrl = REG_READ(CLIC_INT_CTRL_REG(line));
    TEST_ASSERT_NOT_EQUAL(0, ctrl & CLIC_INT_ATTR_SHV);
    TEST_ASSERT_EQUAL_HEX32(0x1Fu << 24, ctrl & (0x1Fu << 24));
    TEST_ASSERT_EQUAL_HEX32(0x3u << 22, ctrl & (0x3u << 22));

    esp_cpu_intr_edge_ack(s_isr_intno);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_enable(handle));

    /* Hardware-vectored (SHV=1) entry auto-clears clicintip before ISR runs */
    set_edge_source(1);
    vTaskDelay(2);
    TEST_ASSERT_EQUAL_INT(1, s_isr_count);
    TEST_ASSERT_EQUAL_HEX32(0, s_isr_ctrl_at_entry & CLIC_INT_IP);

    set_edge_source(0);
    TEST_ASSERT_EQUAL(ESP_OK, esp_intr_free(handle));
}

#endif /* SOC_INT_CLIC_SUPPORTED */

void app_main(void)
{
    UNITY_BEGIN();
#if SOC_INT_CLIC_SUPPORTED
    RUN_TEST(test_clic_edge_fires_once_with_ack);
    RUN_TEST(test_clic_shv_autoclears_pending);
#endif
    UNITY_END();
    fflush(stdout);
}
