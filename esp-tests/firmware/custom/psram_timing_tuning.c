/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_SPIRAM=y
    - CONFIG_SPIRAM_SPEED_80M=y
    - CONFIG_ESPTOOLPY_FLASHFREQ_80M=y
  dependencies:
    - unity
    - esp_psram
    - esp_hw_support
    - heap
    - spi_flash
    - esp_partition
*/
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "sdkconfig.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static uint8_t flash_pattern_byte(uint32_t off)
{
    return (uint8_t)((off * 17U) ^ (off >> 8) ^ 0x69U);
}

static void test_psram_high_speed_init(void)
{
#if !defined(CONFIG_SPIRAM_SPEED_80M) && !defined(CONFIG_SPIRAM_SPEED_120M)
    TEST_FAIL_MESSAGE("CONFIG_SPIRAM_SPEED_80M or CONFIG_SPIRAM_SPEED_120M must be enabled");
#endif
    printf("PSRAM_TIMING_SPEED_MHZ=%d\n", CONFIG_SPIRAM_SPEED);
    TEST_ASSERT_TRUE(esp_psram_is_initialized());
    size_t psram_size = esp_psram_get_size();
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4U * 1024U * 1024U, (uint32_t)psram_size);
}

static void test_psram_and_flash_after_tuning(void)
{
    /* 256 KiB spans four 64 KiB MMU pages. */
    const size_t words = (256U * 1024U) / sizeof(uint32_t);
    uint32_t *buf = heap_caps_malloc(words * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    TEST_ASSERT_NOT_NULL(buf);
    TEST_ASSERT_TRUE(esp_ptr_external_ram(buf));

    for (size_t i = 0; i < words; i++) {
        buf[i] = (uint32_t)(i * 0x01010101U ^ 0x5A5AA5A5U);
    }
    for (size_t i = 0; i < words; i++) {
        uint32_t expected = (uint32_t)(i * 0x01010101U ^ 0x5A5AA5A5U);
        if (buf[i] != expected) {
            TEST_ASSERT_EQUAL_HEX32(expected, buf[i]);
        }
    }
    heap_caps_free(buf);

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    TEST_ASSERT_NOT_NULL(part);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4096, part->size);

    uint32_t base = part->address;
    static uint8_t write_buf[4096];
    static uint8_t read_buf[64];
    for (uint32_t i = 0; i < sizeof(write_buf); i++) {
        write_buf[i] = flash_pattern_byte(base + i);
    }

    TEST_ESP_OK(esp_flash_erase_region(NULL, base, sizeof(write_buf)));
    TEST_ESP_OK(esp_flash_write(NULL, write_buf, base, sizeof(write_buf)));

    static const uint32_t offsets[] = {0, 3, 64, 513, 2048};
    for (size_t k = 0; k < sizeof(offsets) / sizeof(offsets[0]); k++) {
        uint32_t off = base + offsets[k];
        memset(read_buf, 0xA5, sizeof(read_buf));
        TEST_ESP_OK(esp_flash_read(NULL, read_buf, off, sizeof(read_buf)));
        for (size_t i = 0; i < sizeof(read_buf); i++) {
            TEST_ASSERT_EQUAL_HEX8(flash_pattern_byte(off + (uint32_t)i), read_buf[i]);
        }
    }

    const void *mapped = NULL;
    esp_partition_mmap_handle_t handle = 0;
    TEST_ESP_OK(esp_partition_mmap(part, 0, sizeof(write_buf), ESP_PARTITION_MMAP_DATA,
                                   &mapped, &handle));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(write_buf, mapped, sizeof(write_buf));
    esp_partition_munmap(handle);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_psram_high_speed_init);
    RUN_TEST(test_psram_and_flash_after_tuning);
    UNITY_END();
    fflush(stdout);
}
