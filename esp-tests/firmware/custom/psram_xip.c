/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_SPIRAM=y
    - CONFIG_SPIRAM_XIP_FROM_PSRAM=y
  dependencies:
    - unity
    - esp_psram
    - esp_hw_support
    - esp_mm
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
#include "esp_mmu_map.h"
#include "esp_partition.h"
#include "esp_private/esp_psram_extram.h"
#include "esp_psram.h"
#include "sdkconfig.h"
#include "unity.h"

static const uint8_t s_xip_rodata[256] = {
    0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
    0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
    0x01, 0x12, 0x23, 0x34, 0x45, 0x56, 0x67, 0x78,
    0x89, 0x9A, 0xAB, 0xBC, 0xCD, 0xDE, 0xEF, 0xF0,
    0x02, 0x13, 0x24, 0x35, 0x46, 0x57, 0x68, 0x79,
    0x8A, 0x9B, 0xAC, 0xBD, 0xCE, 0xDF, 0xE0, 0xF1,
    0x03, 0x14, 0x25, 0x36, 0x47, 0x58, 0x69, 0x7A,
    0x8B, 0x9C, 0xAD, 0xBE, 0xCF, 0xD0, 0xE1, 0xF2,
    0x04, 0x15, 0x26, 0x37, 0x48, 0x59, 0x6A, 0x7B,
    0x8C, 0x9D, 0xAE, 0xBF, 0xC0, 0xD1, 0xE2, 0xF3,
    0x05, 0x16, 0x27, 0x38, 0x49, 0x5A, 0x6B, 0x7C,
    0x8D, 0x9E, 0xAF, 0xB0, 0xC1, 0xD2, 0xE3, 0xF4,
    0x06, 0x17, 0x28, 0x39, 0x4A, 0x5B, 0x6C, 0x7D,
    0x8E, 0x9F, 0xA0, 0xB1, 0xC2, 0xD3, 0xE4, 0xF5,
    0x07, 0x18, 0x29, 0x3A, 0x4B, 0x5C, 0x6D, 0x7E,
    0x8F, 0x90, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6,
    0x08, 0x19, 0x2A, 0x3B, 0x4C, 0x5D, 0x6E, 0x7F,
    0x80, 0x91, 0xA2, 0xB3, 0xC4, 0xD5, 0xE6, 0xF7,
    0x09, 0x1A, 0x2B, 0x3C, 0x4D, 0x5E, 0x6F, 0x70,
    0x81, 0x92, 0xA3, 0xB4, 0xC5, 0xD6, 0xE7, 0xF8,
    0x0A, 0x1B, 0x2C, 0x3D, 0x4E, 0x5F, 0x60, 0x71,
    0x82, 0x93, 0xA4, 0xB5, 0xC6, 0xD7, 0xE8, 0xF9,
    0x0B, 0x1C, 0x2D, 0x3E, 0x4F, 0x50, 0x61, 0x72,
    0x83, 0x94, 0xA5, 0xB6, 0xC7, 0xD8, 0xE9, 0xFA,
    0x0C, 0x1D, 0x2E, 0x3F, 0x40, 0x51, 0x62, 0x73,
    0x84, 0x95, 0xA6, 0xB7, 0xC8, 0xD9, 0xEA, 0xFB,
    0x0D, 0x1E, 0x2F, 0x30, 0x41, 0x52, 0x63, 0x74,
    0x85, 0x96, 0xA7, 0xB8, 0xC9, 0xDA, 0xEB, 0xFC,
    0x0E, 0x1F, 0x20, 0x31, 0x42, 0x53, 0x64, 0x75,
    0x86, 0x97, 0xA8, 0xB9, 0xCA, 0xDB, 0xEC, 0xFD,
    0x0F, 0x10, 0x21, 0x32, 0x43, 0x54, 0x65, 0x76,
    0x87, 0x98, 0xA9, 0xBA, 0xCB, 0xDC, 0xED, 0xFE,
};

static __attribute__((noinline)) uint32_t xip_compute_checksum(const uint8_t *data, size_t len)
{
    uint32_t acc = 0x811C9DC5U;
    for (size_t i = 0; i < len; i++) {
        acc ^= data[i];
        acc *= 0x01000193U;
    }
    return acc;
}

static uint32_t expected_rodata_checksum(void)
{
    uint32_t acc = 0x811C9DC5U;
    for (size_t row = 0; row < 16; row++) {
        for (size_t col = 0; col < 16; col++) {
            uint8_t b = (uint8_t)((col << 4) | ((col + row) & 0xFU));
            acc ^= b;
            acc *= 0x01000193U;
        }
    }
    return acc;
}

void setUp(void) {}
void tearDown(void) {}

static void test_xip_text_and_rodata_in_psram(void)
{
#if !defined(CONFIG_SPIRAM_XIP_FROM_PSRAM) || !defined(CONFIG_SPIRAM_FETCH_INSTRUCTIONS) || \
    !defined(CONFIG_SPIRAM_RODATA)
    TEST_FAIL_MESSAGE("CONFIG_SPIRAM_XIP_FROM_PSRAM must be enabled");
#endif
    TEST_ASSERT_TRUE(esp_psram_is_initialized());
    size_t psram_size = esp_psram_get_size();
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4U * 1024U * 1024U, (uint32_t)psram_size);

    TEST_ASSERT_TRUE(esp_psram_check_ptr_addr((const void *)xip_compute_checksum));
    TEST_ASSERT_TRUE(esp_psram_check_ptr_addr(s_xip_rodata));

    esp_paddr_t paddr = 0;
    mmu_target_t target = MMU_TARGET_FLASH0;
    TEST_ESP_OK(esp_mmu_vaddr_to_paddr((void *)xip_compute_checksum, &paddr, &target));
    TEST_ASSERT_EQUAL(MMU_TARGET_PSRAM0, target);

    paddr = 0;
    target = MMU_TARGET_FLASH0;
    TEST_ESP_OK(esp_mmu_vaddr_to_paddr((void *)s_xip_rodata, &paddr, &target));
    TEST_ASSERT_EQUAL(MMU_TARGET_PSRAM0, target);

    uint32_t expected = expected_rodata_checksum();
    TEST_ASSERT_EQUAL_HEX32(expected, xip_compute_checksum(s_xip_rodata, sizeof(s_xip_rodata)));
}

static void test_xip_heap_and_spi1_flash_ops(void)
{
    uint32_t expected = expected_rodata_checksum();

    const size_t words = (256U * 1024U) / sizeof(uint32_t);
    uint32_t *buf = heap_caps_malloc(words * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    TEST_ASSERT_NOT_NULL(buf);
    TEST_ASSERT_TRUE(esp_ptr_external_ram(buf));

    for (size_t i = 0; i < words; i++) {
        buf[i] = (uint32_t)(i * 0x9E3779B9U ^ 0xA55A5AA5U);
    }
    for (size_t i = 0; i < words; i++) {
        uint32_t val = (uint32_t)(i * 0x9E3779B9U ^ 0xA55A5AA5U);
        if (buf[i] != val) {
            TEST_ASSERT_EQUAL_HEX32(val, buf[i]);
        }
    }
    heap_caps_free(buf);

    /* PSRAM heap writes must not disturb XIP text or rodata pages. */
    TEST_ASSERT_EQUAL_HEX32(expected, xip_compute_checksum(s_xip_rodata, sizeof(s_xip_rodata)));

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    TEST_ASSERT_NOT_NULL(part);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4096, part->size);

    uint32_t base = part->address;
    TEST_ESP_OK(esp_flash_erase_region(NULL, base, 4096));
    TEST_ESP_OK(esp_flash_write(NULL, s_xip_rodata, base, sizeof(s_xip_rodata)));

    uint8_t read_buf[sizeof(s_xip_rodata)];
    memset(read_buf, 0x5A, sizeof(read_buf));
    TEST_ESP_OK(esp_flash_read(NULL, read_buf, base, sizeof(read_buf)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(s_xip_rodata, read_buf, sizeof(s_xip_rodata));

    const void *mapped = NULL;
    esp_partition_mmap_handle_t handle = 0;
    TEST_ESP_OK(esp_partition_mmap(part, 0, sizeof(s_xip_rodata), ESP_PARTITION_MMAP_DATA,
                                   &mapped, &handle));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(s_xip_rodata, mapped, sizeof(s_xip_rodata));
    esp_partition_munmap(handle);

    TEST_ASSERT_EQUAL_HEX32(expected, xip_compute_checksum(s_xip_rodata, sizeof(s_xip_rodata)));
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_xip_text_and_rodata_in_psram);
    RUN_TEST(test_xip_heap_and_spi1_flash_ops);
    UNITY_END();
    fflush(stdout);
}
