/*
 * QTest for the interrupt status of the ESP UART.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "hw/char/esp32_uart.h"
#include "hw/misc/esp32_reg.h"
#include "esp-qtest.h"

typedef struct {
    const char *machine;
    uint32_t uart_base;
} UartCase;

static bool tx_done(QTestState *qts, uint32_t base)
{
    return esp_reg_readl(qts, base, A_UART_INT_RAW) &
           R_UART_INT_RAW_TX_DONE_MASK;
}

/* TX_DONE is set by the end of a transmission, and stays until it is cleared */
static void test_tx_done(const void *data)
{
    const UartCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    uint32_t base = c->uart_base;

    g_assert_false(tx_done(qts, base));

    for (int i = 0; i < 2; i++) {
        esp_reg_writel(qts, base, A_UART_FIFO, 'x');
        g_assert_true(tx_done(qts, base));
        g_assert_true(tx_done(qts, base));

        esp_reg_writel(qts, base, A_UART_INT_CLR, R_UART_INT_CLR_TX_DONE_MASK);
        g_assert_false(tx_done(qts, base));
    }

    qtest_quit(qts);
}

static void register_uart_tests(void)
{
    static const UartCase esp32 = { "esp32", DR_REG_UART_BASE };
    static const UartCase esp32s3 = { "esp32s3", 0x60000000 };

    if (qtest_has_machine(esp32.machine)) {
        qtest_add_data_func("/esp/uart/tx-done/esp32", &esp32, test_tx_done);
    }
    if (qtest_has_machine(esp32s3.machine)) {
        qtest_add_data_func("/esp/uart/tx-done/esp32s3", &esp32s3,
                            test_tx_done);
    }
}

ESP_QTEST_SUITE(register_uart_tests)
