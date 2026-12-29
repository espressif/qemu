/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ESPTOOLPY_FLASHMODE_QIO=y
    - CONFIG_ESPTOOLPY_FLASHSIZE_8MB=y
    - CONFIG_SPIRAM=y
    - CONFIG_SPIRAM_MODE_OCT=y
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

static uint8_t pattern_byte(uint32_t off)
{
    return (uint8_t)((off * 13U) ^ (off >> 8) ^ 0x3CU);
}

static void test_octal_psram_8mb_rw(void)
{
#ifndef CONFIG_SPIRAM_MODE_OCT
    TEST_FAIL_MESSAGE("CONFIG_SPIRAM_MODE_OCT must be enabled");
#endif
    TEST_ASSERT_TRUE(esp_psram_is_initialized());
    size_t psram_size = esp_psram_get_size();
    printf("OCTAL_PSRAM_SIZE_MB=%zu\n", psram_size / (1024U * 1024U));
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(8U * 1024U * 1024U, (uint32_t)psram_size);

    /* Allocate 512 KiB across 8 MMU pages in octal PSRAM. */
    const size_t words = (512U * 1024U) / sizeof(uint32_t);
    uint32_t *buf = heap_caps_malloc(words * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    TEST_ASSERT_NOT_NULL(buf);
    TEST_ASSERT_TRUE(esp_ptr_external_ram(buf));

    for (size_t i = 0; i < words; i++) {
        buf[i] = (uint32_t)(i * 0x9E3779B9U ^ 0x55AA33CCU);
    }
    for (size_t i = 0; i < words; i++) {
        uint32_t expected = (uint32_t)(i * 0x9E3779B9U ^ 0x55AA33CCU);
        if (buf[i] != expected) {
            TEST_ASSERT_EQUAL_HEX32(expected, buf[i]);
        }
    }
    heap_caps_free(buf);
}

static void test_qio_8mb_flash_rw(void)
{
#ifndef CONFIG_ESPTOOLPY_FLASHMODE_QIO
    TEST_FAIL_MESSAGE("CONFIG_ESPTOOLPY_FLASHMODE_QIO must be enabled");
#endif
    uint32_t flash_size = 0;
    TEST_ESP_OK(esp_flash_get_physical_size(NULL, &flash_size));
    TEST_ASSERT_EQUAL_UINT32(8U * 1024U * 1024U, flash_size);

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    TEST_ASSERT_NOT_NULL(part);

    uint32_t base = part->address;
    static uint8_t write_buf[4096];
    static uint8_t read_buf[64];
    for (uint32_t i = 0; i < sizeof(write_buf); i++) {
        write_buf[i] = pattern_byte(base + i);
    }

    TEST_ESP_OK(esp_flash_erase_region(NULL, base, sizeof(write_buf)));
    TEST_ESP_OK(esp_flash_write(NULL, write_buf, base, sizeof(write_buf)));

    static const uint32_t offsets[] = {0, 3, 64, 513, 2048};
    for (size_t k = 0; k < sizeof(offsets) / sizeof(offsets[0]); k++) {
        uint32_t off = base + offsets[k];
        memset(read_buf, 0xA5, sizeof(read_buf));
        TEST_ESP_OK(esp_flash_read(NULL, read_buf, off, sizeof(read_buf)));
        for (size_t i = 0; i < sizeof(read_buf); i++) {
            TEST_ASSERT_EQUAL_HEX8(pattern_byte(off + (uint32_t)i), read_buf[i]);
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
    RUN_TEST(test_octal_psram_8mb_rw);
    RUN_TEST(test_qio_8mb_flash_rw);
    UNITY_END();
    fflush(stdout);
}
