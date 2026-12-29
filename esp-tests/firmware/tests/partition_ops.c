/*
idf-build-file:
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
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static const esp_partition_t *find_test_partition(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (part == NULL) {
        /* Fallback for standalone idf.py build-file runs with default partitions. */
        part = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    }
    return part;
}

static void test_flash_physical_size(void)
{
    uint32_t size = 0;
    TEST_ESP_OK(esp_flash_get_physical_size(NULL, &size));
    uint32_t size_mb = size / (1024U * 1024U);
    printf("PARTITION_OPS_FLASH_SIZE_MB=%" PRIu32 "\n", size_mb);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(2, size_mb);
}

static void test_partition_erase_write_read_mmap(void)
{
    const esp_partition_t *part = find_test_partition();
    TEST_ASSERT_NOT_NULL(part);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(8192, part->size);

    /* Erase two sectors so writes cross a 4 KiB sector boundary. */
    const size_t erase_len = 8192;
    TEST_ESP_OK(esp_partition_erase_range(part, 0, erase_len));

    uint8_t check[64];
    TEST_ESP_OK(esp_partition_read(part, 0, check, sizeof(check)));
    for (size_t i = 0; i < sizeof(check); i++) {
        TEST_ASSERT_EQUAL_HEX8(0xFF, check[i]);
    }

    static uint8_t tx[512];
    static uint8_t rx[512];
    for (size_t i = 0; i < sizeof(tx); i++) {
        tx[i] = (uint8_t)((i * 29 + 7) ^ 0xA5);
    }

    const size_t write_offset = 4096 - 127;
    TEST_ESP_OK(esp_partition_write(part, write_offset, tx, sizeof(tx)));

    memset(rx, 0, sizeof(rx));
    TEST_ESP_OK(esp_partition_read(part, write_offset, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx, rx, sizeof(tx));

    const void *mapped = NULL;
    esp_partition_mmap_handle_t handle = 0;
    TEST_ESP_OK(esp_partition_mmap(part, 0, erase_len, ESP_PARTITION_MMAP_DATA,
                                   &mapped, &handle));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx, (const uint8_t *)mapped + write_offset, sizeof(tx));
    esp_partition_munmap(handle);

    TEST_ESP_OK(esp_partition_erase_range(part, 0, erase_len));
    TEST_ESP_OK(esp_partition_read(part, write_offset, rx, 64));
    for (size_t i = 0; i < 64; i++) {
        TEST_ASSERT_EQUAL_HEX8(0xFF, rx[i]);
    }
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_flash_physical_size);
    RUN_TEST(test_partition_erase_write_read_mmap);
    UNITY_END();
    fflush(stdout);
}
