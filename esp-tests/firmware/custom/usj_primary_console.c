/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y
  dependencies:
    - unity
    - esp_driver_usb_serial_jtag
*/
#include <stdio.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "unity.h"

#ifndef CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#error "CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG must be enabled"
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_usj_primary_console_connected_and_tx(void)
{
    /*
     * Wait past the no-SOF confirmation window so the connection monitor
     * confirms that SOF frames are arriving from the attached host.
     */
    vTaskDelay(pdMS_TO_TICKS(50));
    TEST_ASSERT_TRUE(usb_serial_jtag_is_connected());

    printf("USJ_PRIMARY_TX_OK target=%s\n", CONFIG_IDF_TARGET);
    fflush(stdout);
}

static void test_usj_primary_console_driver_rx_tx(void)
{
    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 256,
        .tx_buffer_size = 256,
    };
    TEST_ESP_OK(usb_serial_jtag_driver_install(&cfg));
    usb_serial_jtag_vfs_use_driver();

    const char ready[] = "USJ_PRIMARY_RX_READY\n";
    int written = usb_serial_jtag_write_bytes(ready, strlen(ready),
                                              pdMS_TO_TICKS(2000));
    TEST_ASSERT_EQUAL_INT((int)strlen(ready), written);
    TEST_ESP_OK(usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(2000)));

    char rx_buf[32] = { 0 };
    size_t rx_len = 0;
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(5000);
    while (rx_len < sizeof(rx_buf) - 1) {
        TickType_t now = xTaskGetTickCount();
        if ((int32_t)(deadline - now) <= 0) {
            break;
        }
        int n = usb_serial_jtag_read_bytes(rx_buf + rx_len, 1,
                                           deadline - now);
        if (n <= 0) {
            break;
        }
        if (rx_buf[rx_len] == '\n' || rx_buf[rx_len] == '\r') {
            rx_buf[rx_len] = '\0';
            if (rx_len > 0) {
                break;
            }
            continue;
        }
        rx_len++;
    }
    TEST_ASSERT_EQUAL_STRING("PING_USJ", rx_buf);

    /* Multi-packet TX (>64-byte EP1 FIFO) plus ZLP completion */
    char burst[100];
    memcpy(burst, "USJ_BURST_TX:", 13);
    memset(burst + 13, 'X', 80);
    burst[93] = '\n';
    written = usb_serial_jtag_write_bytes(burst, 94, pdMS_TO_TICKS(2000));
    TEST_ASSERT_EQUAL_INT(94, written);
    TEST_ESP_OK(usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(2000)));

    usb_serial_jtag_vfs_use_nonblocking();
    TEST_ESP_OK(usb_serial_jtag_driver_uninstall());
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_usj_primary_console_driver_rx_tx);
    RUN_TEST(test_usj_primary_console_connected_and_tx);
    UNITY_END();
    fflush(stdout);
}
