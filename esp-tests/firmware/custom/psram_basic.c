/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_SPIRAM=y
  dependencies:
    - unity
    - esp_psram
    - esp_hw_support
    - heap
*/
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_psram.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_psram_initialized_and_size(void)
{
    TEST_ASSERT_TRUE(esp_psram_is_initialized());
    size_t psram_size = esp_psram_get_size();
    printf("PSRAM_BASIC_SIZE_MB=%zu\n", psram_size / (1024U * 1024U));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4U * 1024U * 1024U, (uint32_t)psram_size);
}

static void test_psram_multipage_rw(void)
{
    /* 256 KiB crosses multiple 64 KiB MMU pages. */
    const size_t words = (256U * 1024U) / sizeof(uint32_t);
    uint32_t *buf = heap_caps_malloc(words * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    TEST_ASSERT_NOT_NULL(buf);
    TEST_ASSERT_TRUE(esp_ptr_external_ram(buf));

    for (size_t i = 0; i < words; i++) {
        buf[i] = (uint32_t)(i * 0x01010101U ^ 0xA55A5AA5U);
    }
    for (size_t i = 0; i < words; i++) {
        uint32_t expected = (uint32_t)(i * 0x01010101U ^ 0xA55A5AA5U);
        if (buf[i] != expected) {
            TEST_ASSERT_EQUAL_HEX32(expected, buf[i]);
        }
    }
    heap_caps_free(buf);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_psram_initialized_and_size);
    RUN_TEST(test_psram_multipage_rw);
    UNITY_END();
    fflush(stdout);
}
