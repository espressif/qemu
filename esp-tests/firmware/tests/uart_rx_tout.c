/*
idf-build-file:
  config:
    - CONFIG_ESP_CONSOLE_UART_DEFAULT=y
  dependencies:
    - unity
    - esp_driver_uart
*/
#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_uart_driver_short_packet_rx_timeout(void)
{
    /*
     * Install the IDF UART driver with its default thresholds (RX full at 120
     * bytes, RX timeout enabled). A 4-byte packet can only be delivered to
     * uart_read_bytes() when RXFIFO_TOUT fires.
     */
    TEST_ASSERT_EQUAL(ESP_OK,
                      uart_driver_install(UART_NUM_0, 256, 0, 0, NULL, 0));

    printf("UART_RX_TOUT_READY\n");
    fflush(stdout);

    uint8_t buf[8] = { 0 };
    int len = uart_read_bytes(UART_NUM_0, buf, 4, pdMS_TO_TICKS(2000));
    uart_driver_delete(UART_NUM_0);

    TEST_ASSERT_EQUAL_INT(4, len);
    TEST_ASSERT_EQUAL_MEMORY("PING", buf, 4);
}

void app_main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_uart_driver_short_packet_rx_timeout);
    UNITY_END();
    fflush(stdout);
}
