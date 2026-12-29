/*
idf-build-file:
  dependencies:
    - unity
    - esp_driver_spi
*/
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "soc/soc_caps.h"
#include "soc/spi_pins.h"
#include "unity.h"

#define FLASH_CMD_WRSR  0x01
#define FLASH_CMD_PP    0x02
#define FLASH_CMD_READ  0x03
#define FLASH_CMD_WREN  0x06
#define FLASH_CMD_QPP   0x32
#define FLASH_CMD_RDID  0x9F
#define FLASH_CMD_QIOR  0xEB

void setUp(void) {}
void tearDown(void) {}

static void flash_wren(spi_device_handle_t dev)
{
    spi_transaction_ext_t t = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY,
            .cmd = FLASH_CMD_WREN,
        },
        .command_bits = 8,
        .address_bits = 0,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_polling_transmit(dev, &t.base));
}

static uint32_t flash_rdid(spi_device_handle_t dev)
{
    uint8_t id[4] = { 0 };
    spi_transaction_ext_t t = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_USE_RXDATA,
            .cmd = FLASH_CMD_RDID,
            .rxlength = 24,
        },
        .command_bits = 8,
        .address_bits = 0,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_polling_transmit(dev, &t.base));
    memcpy(id, t.base.rx_data, 3);
    return (uint32_t)id[0] | ((uint32_t)id[1] << 8) | ((uint32_t)id[2] << 16);
}

static void flash_enable_quad(spi_device_handle_t dev)
{
    flash_wren(dev);
    spi_transaction_ext_t t = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_USE_TXDATA,
            .cmd = FLASH_CMD_WRSR,
            .length = 16,
            .tx_data = { 0x00, 0x02 },
        },
        .command_bits = 8,
        .address_bits = 0,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_polling_transmit(dev, &t.base));
}

static void test_gpspi_spi2_and_spi3_master(void)
{
    spi_bus_config_t bus2 = {
        .mosi_io_num = SPI2_IOMUX_PIN_NUM_MOSI,
        .miso_io_num = SPI2_IOMUX_PIN_NUM_MISO,
        .sclk_io_num = SPI2_IOMUX_PIN_NUM_CLK,
        .quadwp_io_num = SPI2_IOMUX_PIN_NUM_WP,
        .quadhd_io_num = SPI2_IOMUX_PIN_NUM_HD,
        .max_transfer_sz = 40 * 1024,
        .flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_QUAD,
    };
    TEST_ESP_OK(spi_bus_initialize(SPI2_HOST, &bus2, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev2_cfg = {
        .clock_speed_hz = 10 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = SPI2_IOMUX_PIN_NUM_CS,
        .queue_size = 4,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    spi_device_handle_t dev2 = NULL;
    TEST_ESP_OK(spi_bus_add_device(SPI2_HOST, &dev2_cfg, &dev2));

#if SOC_SPI_PERIPH_NUM > 2
    /* Also bring up SPI3 concurrently on GDMA */
    spi_bus_config_t bus3 = {
        .mosi_io_num = 1,
        .miso_io_num = 2,
        .sclk_io_num = 3,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4096,
        .flags = SPICOMMON_BUSFLAG_MASTER,
    };
    TEST_ESP_OK(spi_bus_initialize(SPI3_HOST, &bus3, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev3_cfg = {
        .clock_speed_hz = 10 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = 4,
        .queue_size = 4,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    spi_device_handle_t dev3 = NULL;
    TEST_ESP_OK(spi_bus_add_device(SPI3_HOST, &dev3_cfg, &dev3));
#endif

    /* 1. Polling RDID on SPI2 (and SPI3 where present) */
    TEST_ASSERT_EQUAL_HEX32(0x1640C8, flash_rdid(dev2));
#if SOC_SPI_PERIPH_NUM > 2
    TEST_ASSERT_EQUAL_HEX32(0x1640C8, flash_rdid(dev3));
#endif

    /* 2. Interrupt-driven GDMA QSPI write (0x32) + QIO read (0xEB) on SPI2 */
    flash_enable_quad(dev2);
    uint8_t *tx_page = heap_caps_malloc(256, MALLOC_CAP_DMA);
    uint8_t *rx_page = heap_caps_malloc(256, MALLOC_CAP_DMA);
    TEST_ASSERT_NOT_NULL(tx_page);
    TEST_ASSERT_NOT_NULL(rx_page);
    for (int i = 0; i < 256; i++) {
        tx_page[i] = (uint8_t)(i ^ 0x5A);
    }

    flash_wren(dev2);
    spi_transaction_ext_t qpp = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_MODE_QIO,
            .cmd = FLASH_CMD_QPP,
            .addr = 0x00C000,
            .length = 256 * 8,
            .tx_buffer = tx_page,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_transmit(dev2, &qpp.base));

    memset(rx_page, 0, 256);
    spi_transaction_ext_t qior = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_MODE_QIO |
                     SPI_TRANS_MULTILINE_ADDR,
            .cmd = FLASH_CMD_QIOR,
            .addr = 0x00C000,
            .rxlength = 256 * 8,
            .rx_buffer = rx_page,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 6,
    };
    TEST_ESP_OK(spi_device_transmit(dev2, &qior.base));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx_page, rx_page, 256);

    /* 3. CS_KEEP_ACTIVE split transaction on SPI2 (LCD panel IO pattern) */
    TEST_ESP_OK(spi_device_acquire_bus(dev2, portMAX_DELAY));
    spi_transaction_ext_t hdr = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY | SPI_TRANS_CS_KEEP_ACTIVE,
            .cmd = FLASH_CMD_READ,
            .addr = 0x00C000,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_polling_transmit(dev2, &hdr.base));
    memset(rx_page, 0, 256);
    spi_transaction_ext_t body = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY,
            .rxlength = 256 * 8,
            .rx_buffer = rx_page,
        },
        .command_bits = 0,
        .address_bits = 0,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_transmit(dev2, &body.base));
    spi_device_release_bus(dev2);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx_page, rx_page, 256);

    /* 4. Oversize (> 32 KiB) SCT auto-split GDMA read on SPI2 */
    const size_t big_len = 36 * 1024;
    uint8_t *big_rx = heap_caps_malloc(big_len, MALLOC_CAP_DMA);
    TEST_ASSERT_NOT_NULL(big_rx);
    memset(big_rx, 0, big_len);
    spi_transaction_ext_t big_rd = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY,
            .cmd = FLASH_CMD_READ,
            .addr = 0x000000,
            .rxlength = big_len * 8,
            .rx_buffer = big_rx,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_transmit(dev2, &big_rd.base));
    for (size_t i = 0; i < big_len; i++) {
        uint8_t exp = (uint8_t)((i * 37 + 0x11) & 0xFF);
        TEST_ASSERT_EQUAL_HEX8(exp, big_rx[i]);
    }
    free(big_rx);

#if SOC_SPI_PERIPH_NUM > 2
    /* 5. Concurrent SPI3 GDMA page program + read */
    for (int i = 0; i < 256; i++) {
        tx_page[i] = (uint8_t)((255 - i) ^ 0xA5);
    }
    flash_wren(dev3);
    spi_transaction_ext_t pp3 = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY,
            .cmd = FLASH_CMD_PP,
            .addr = 0x00D000,
            .length = 256 * 8,
            .tx_buffer = tx_page,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_transmit(dev3, &pp3.base));

    memset(rx_page, 0, 256);
    spi_transaction_ext_t rd3 = {
        .base = {
            .flags = SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR |
                     SPI_TRANS_VARIABLE_DUMMY,
            .cmd = FLASH_CMD_READ,
            .addr = 0x00D000,
            .rxlength = 256 * 8,
            .rx_buffer = rx_page,
        },
        .command_bits = 8,
        .address_bits = 24,
        .dummy_bits = 0,
    };
    TEST_ESP_OK(spi_device_transmit(dev3, &rd3.base));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tx_page, rx_page, 256);
#endif

    free(tx_page);
    free(rx_page);
#if SOC_SPI_PERIPH_NUM > 2
    TEST_ESP_OK(spi_bus_remove_device(dev3));
    TEST_ESP_OK(spi_bus_free(SPI3_HOST));
#endif
    TEST_ESP_OK(spi_bus_remove_device(dev2));
    TEST_ESP_OK(spi_bus_free(SPI2_HOST));
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gpspi_spi2_and_spi3_master);
    UNITY_END();
    fflush(stdout);
}
