/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ESPTOOLPY_FLASHSIZE_4MB=y
    - CONFIG_PARTITION_TABLE_TWO_OTA=y
    - CONFIG_COMPILER_OPTIMIZATION_PERF=y
    - CONFIG_APP_PROJECT_VER_FROM_CONFIG=y
    - CONFIG_APP_PROJECT_VER="factory-v1"
  dependencies:
    - unity
    - app_update
    - bootloader_support
    - esp_partition
    - esp_app_format
*/
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "sdkconfig.h"
#include "unity.h"

/*
 * Keep variant-specific functions in flash IROM so both builds execute at
 * overlapping virtual addresses with distinct machine code.
 */
__attribute__((noinline))
static uint32_t variant_compute(uint32_t x)
{
#ifdef CONFIG_COMPILER_OPTIMIZATION_SIZE
    volatile uint32_t acc = x ^ 0x5A5A1234U;
    for (int i = 0; i < 8; i++) {
        acc = (acc << 3) ^ (acc >> 5) ^ (uint32_t)(i * 0x13579BDFU);
    }
    return acc ^ 0x22222222U;
#else
    volatile uint32_t acc = x + 0x11111111U;
    for (int i = 0; i < 4; i++) {
        acc = (acc * 33U) + (uint32_t)(i + 7);
    }
    return acc;
#endif
}

static uint32_t expected_ota_value(uint32_t x)
{
    uint32_t acc = x ^ 0x5A5A1234U;
    for (int i = 0; i < 8; i++) {
        acc = (acc << 3) ^ (acc >> 5) ^ (uint32_t)(i * 0x13579BDFU);
    }
    return acc ^ 0x22222222U;
}

void setUp(void) {}
void tearDown(void) {}

static void test_ota_running_new_app(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    TEST_ASSERT_NOT_NULL(running);
    TEST_ASSERT_EQUAL(ESP_PARTITION_SUBTYPE_APP_OTA_0, running->subtype);
    TEST_ASSERT_EQUAL(ESP_RST_SW, esp_reset_reason());

    const esp_app_desc_t *desc = esp_app_get_description();
    TEST_ASSERT_NOT_NULL(desc);
#ifdef CONFIG_COMPILER_OPTIMIZATION_SIZE
    TEST_ASSERT_EQUAL_STRING("ota-v2", desc->version);
    TEST_ASSERT_EQUAL_HEX32(expected_ota_value(0x12345678U), variant_compute(0x12345678U));
#endif
}

static void install_ota_and_reboot(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *ota0 = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, NULL);
    const esp_partition_t *staging = esp_partition_find_first(
        ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, NULL);

    if (running == NULL || ota0 == NULL) {
        printf("OTA_SWITCH_ERROR missing partitions\n");
        fflush(stdout);
        return;
    }

    /*
     * Use the staged v2 image from ota_1 when present; fall back to cloning
     * the running factory image for standalone idf.py build-file runs.
     */
    const esp_partition_t *src = running;
    if (staging != NULL) {
        uint8_t magic = 0;
        if (esp_partition_read(staging, 0, &magic, 1) == ESP_OK &&
            magic == ESP_IMAGE_HEADER_MAGIC) {
            src = staging;
        }
    }

    esp_partition_pos_t src_pos = {
        .offset = src->address,
        .size = src->size,
    };
    esp_image_metadata_t meta = {0};
    ESP_ERROR_CHECK(esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &src_pos, &meta));

    esp_ota_handle_t handle = 0;
    ESP_ERROR_CHECK(esp_ota_begin(ota0, meta.image_len, &handle));

    static uint8_t buf[4096];
    uint32_t offset = 0;
    while (offset < meta.image_len) {
        uint32_t chunk = meta.image_len - offset;
        if (chunk > sizeof(buf)) {
            chunk = sizeof(buf);
        }
        ESP_ERROR_CHECK(esp_partition_read(src, offset, buf, chunk));
        ESP_ERROR_CHECK(esp_ota_write(handle, buf, chunk));
        offset += chunk;
    }

    ESP_ERROR_CHECK(esp_ota_end(handle));
    ESP_ERROR_CHECK(esp_ota_set_boot_partition(ota0));

    printf("OTA_SWITCH_REBOOTING val=0x%08" PRIx32 " ver=%s len=%" PRIu32 "\n",
           variant_compute(0x12345678U), esp_app_get_description()->version,
           meta.image_len);
    fflush(stdout);
    esp_restart();
}

void app_main(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (running != NULL && running->subtype == ESP_PARTITION_SUBTYPE_APP_FACTORY) {
        install_ota_and_reboot();
        return;
    }

    UNITY_BEGIN();
    RUN_TEST(test_ota_running_new_app);
    UNITY_END();
    fflush(stdout);
}
