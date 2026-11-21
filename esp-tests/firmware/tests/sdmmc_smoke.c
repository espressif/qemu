/*
idf-build-file:
  dependencies:
    - unity
    - fatfs
    - sdmmc
    - esp_driver_sdmmc
*/
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "soc/soc_caps.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void init_slot_config(sdmmc_slot_config_t *slot)
{
    *slot = (sdmmc_slot_config_t)SDMMC_SLOT_CONFIG_DEFAULT();
    slot->width = 4;
#if SOC_SDMMC_USE_GPIO_MATRIX
    slot->clk = 36;
    slot->cmd = 35;
    slot->d0 = 37;
    slot->d1 = 38;
    slot->d2 = 33;
    slot->d3 = 34;
#endif
}

static void test_sdmmc_multiblock_and_fatfs(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot_config;
    init_slot_config(&slot_config);

    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = true,
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };

    sdmmc_card_t *card = NULL;
    TEST_ESP_OK(esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot_config,
                                        &mount_config, &card));
    TEST_ASSERT_NOT_NULL(card);

    /* Write & read back a file via FATFS */
    const char *msg = "ESP_QEMU_SDMMC_FATFS_TEST_OK\n";
    FILE *f = fopen("/sdcard/hello.txt", "wb");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL(strlen(msg), fwrite(msg, 1, strlen(msg), f));
    TEST_ASSERT_EQUAL(0, fclose(f));

    char rbuf[64] = {0};
    f = fopen("/sdcard/hello.txt", "rb");
    TEST_ASSERT_NOT_NULL(f);
    size_t n = fread(rbuf, 1, sizeof(rbuf) - 1, f);
    TEST_ASSERT_EQUAL(0, fclose(f));
    TEST_ASSERT_EQUAL(strlen(msg), n);
    TEST_ASSERT_EQUAL_STRING(msg, rbuf);

    /* Exercise >16 KiB multi-block DMA transfer (32 KiB = 64 sectors) */
    const size_t xfer_bytes = 32 * 1024;
    uint8_t *wdata = malloc(xfer_bytes);
    uint8_t *rdata = malloc(xfer_bytes);
    TEST_ASSERT_NOT_NULL(wdata);
    TEST_ASSERT_NOT_NULL(rdata);
    for (size_t i = 0; i < xfer_bytes; i++) {
        wdata[i] = (uint8_t)((i * 37 + 13) & 0xFF);
    }

    f = fopen("/sdcard/big.bin", "wb");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL(xfer_bytes, fwrite(wdata, 1, xfer_bytes, f));
    TEST_ASSERT_EQUAL(0, fclose(f));

    memset(rdata, 0, xfer_bytes);
    f = fopen("/sdcard/big.bin", "rb");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL(xfer_bytes, fread(rdata, 1, xfer_bytes, f));
    TEST_ASSERT_EQUAL(0, fclose(f));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(wdata, rdata, xfer_bytes);

    free(wdata);
    free(rdata);
    TEST_ESP_OK(esp_vfs_fat_sdcard_unmount("/sdcard", card));
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sdmmc_multiblock_and_fatfs);
    UNITY_END();
    fflush(stdout);
}
