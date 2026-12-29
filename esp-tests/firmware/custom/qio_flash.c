/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ESPTOOLPY_FLASHMODE_QIO=y
    - CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y
  dependencies:
    - unity
    - spi_flash
    - esp_partition
*/
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_flash.h"
#include "esp_partition.h"
#include "sdkconfig.h"
#include "unity.h"

#define READ_LEN 64

void setUp(void) {}
void tearDown(void) {}

static uint8_t pattern_byte(uint32_t off)
{
    return (uint8_t)((off * 7U) ^ (off >> 8) ^ 0x5AU);
}

static void test_qio_flash_id_and_size(void)
{
#ifndef CONFIG_ESPTOOLPY_FLASHMODE_QIO
    TEST_FAIL_MESSAGE("CONFIG_ESPTOOLPY_FLASHMODE_QIO must be enabled");
#endif
    uint32_t id = 0;
    uint32_t size = 0;
    TEST_ESP_OK(esp_flash_read_id(NULL, &id));
    TEST_ASSERT_NOT_EQUAL_HEX32(0, id);
    TEST_ESP_OK(esp_flash_get_physical_size(NULL, &size));
    TEST_ASSERT_EQUAL_UINT32(4U * 1024U * 1024U, size);
}

static void test_qio_spi1_read_write_and_mmap(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    TEST_ASSERT_NOT_NULL(part);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4096, part->size);

    uint32_t base = part->address;
    static uint8_t write_buf[4096];
    static uint8_t read_buf[READ_LEN];
    for (uint32_t i = 0; i < sizeof(write_buf); i++) {
        write_buf[i] = pattern_byte(base + i);
    }

    TEST_ESP_OK(esp_flash_erase_region(NULL, base, sizeof(write_buf)));
    TEST_ESP_OK(esp_flash_write(NULL, write_buf, base, sizeof(write_buf)));

    /* Unaligned and aligned offsets catch wrong SPI1 QIO dummy-cycle shifts. */
    static const uint32_t offsets[] = {0, 1, 4, 64, 257, 1024, 3000};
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
    RUN_TEST(test_qio_flash_id_and_size);
    RUN_TEST(test_qio_spi1_read_write_and_mmap);
    UNITY_END();
    fflush(stdout);
}
