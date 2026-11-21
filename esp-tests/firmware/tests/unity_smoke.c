/*
idf-build-file:
  dependencies:
    - unity
    - esp_timer
*/
#include <inttypes.h>
#include <stdio.h>

#include "esp_chip_info.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_chip_info_cores(void)
{
    esp_chip_info_t info;
    esp_chip_info(&info);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(1, info.cores);
    TEST_ASSERT_LESS_OR_EQUAL_INT(2, info.cores);
}

static void test_virtual_timer_advances(void)
{
    int64_t t0 = esp_timer_get_time();
    vTaskDelay(pdMS_TO_TICKS(20));
    int64_t t1 = esp_timer_get_time();
    TEST_ASSERT_GREATER_OR_EQUAL_INT32(10000, (int32_t)(t1 - t0));
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_chip_info_cores);
    RUN_TEST(test_virtual_timer_advances);
    UNITY_END();
    fflush(stdout);
}
