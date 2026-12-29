/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
    - CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG=y
  dependencies:
    - unity
    - esp_driver_usb_serial_jtag
*/
#include <stdio.h>

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "unity.h"

#ifndef CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG
#error "CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG must be enabled"
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_usj_secondary_console_boots_and_disconnects(void)
{
    /* Wait past the no-SOF confirmation window so the connection monitor tick
     * hook detects that no USB host is attached. */
    vTaskDelay(pdMS_TO_TICKS(50));
    TEST_ASSERT_FALSE(usb_serial_jtag_is_connected());

    printf("USJ_SECONDARY_CONSOLE_OK target=%s\n", CONFIG_IDF_TARGET);
    fflush(stdout);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_usj_secondary_console_boots_and_disconnects);
    UNITY_END();
    fflush(stdout);
}
