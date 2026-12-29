/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y
    - CONFIG_SECURE_FLASH_ENC_ENABLED=y
    - CONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT=y
    - CONFIG_PARTITION_TABLE_OFFSET=0xD000
  dependencies:
    - unity
    - esp_partition
    - spi_flash
    - efuse
    - bootloader_support
*/
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_flash.h"
#include "esp_flash_encrypt.h"
#include "esp_partition.h"
#include "sdkconfig.h"
#include "unity.h"

#if CONFIG_IDF_TARGET_ESP32
#define TARGET_CRYPT_CNT_EFUSE ESP_EFUSE_FLASH_CRYPT_CNT
#define TARGET_CRYPT_CNT_WIDTH 7
#else
#define TARGET_CRYPT_CNT_EFUSE ESP_EFUSE_SPI_BOOT_CRYPT_CNT
#define TARGET_CRYPT_CNT_WIDTH 3
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_flash_encryption_mode_development(void)
{
    uint32_t crypt_cnt = 0;
    TEST_ESP_OK(esp_efuse_read_field_blob(TARGET_CRYPT_CNT_EFUSE, &crypt_cnt,
                                          TARGET_CRYPT_CNT_WIDTH));
    TEST_ASSERT_NOT_EQUAL_UINT32(0, crypt_cnt);
    TEST_ASSERT_EQUAL(ESP_FLASH_ENC_MODE_DEVELOPMENT, esp_get_flash_encryption_mode());
}

static void test_encrypted_flash_write_and_read(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, NULL);
    TEST_ASSERT_NOT_NULL(part);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(4096, part->size);

    uint8_t plaintext[64];
    for (size_t i = 0; i < sizeof(plaintext); i++) {
        plaintext[i] = (uint8_t)i;
    }

    TEST_ESP_OK(esp_flash_erase_region(NULL, part->address, 4096));
    TEST_ESP_OK(esp_flash_write_encrypted(NULL, part->address, plaintext, sizeof(plaintext)));

    uint8_t decrypted[64] = {0};
    TEST_ESP_OK(esp_flash_read_encrypted(NULL, part->address, decrypted, sizeof(decrypted)));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(plaintext, decrypted, sizeof(plaintext));

    uint8_t raw[64] = {0};
    TEST_ESP_OK(esp_flash_read(NULL, raw, part->address, sizeof(raw)));
    TEST_ASSERT_TRUE(memcmp(plaintext, raw, sizeof(plaintext)) != 0);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_flash_encryption_mode_development);
    RUN_TEST(test_encrypted_flash_write_and_read);
    UNITY_END();
    fflush(stdout);
}
