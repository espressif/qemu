/*
 * QTest for ESP UART thresholds, RX timeout, and RX FIFO/AFIFO overflow.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/timer.h"
#include "hw/char/esp32_uart.h"
#include "hw/char/esp32c3_uart.h"
#include "hw/char/esp32c6_uart.h"
#include "hw/char/esp32s3_uart.h"
#include "esp-qtest.h"

typedef enum {
    UART_LAYOUT_ESP32,
    UART_LAYOUT_ESP32S3,
    UART_LAYOUT_ESP32C3,
    UART_LAYOUT_ESP32C6,
} UartLayout;

typedef struct {
    uint32_t base;
    UartLayout layout;
    uint32_t xtal_hz;
} UartInfo;

/*
 * Discover UART0 MMIO base address and register layout dynamically from
 * HMP info mtree / qom-tree so tests cover every ESP machine automatically.
 */
static UartInfo discover_uart0(QTestState *qts)
{
    UartInfo info = { 0 };
    g_autofree char *mtree = qtest_hmp(qts, "info mtree");
    g_autofree char *qom = qtest_hmp(qts, "info qom-tree");

    char **lines = g_strsplit(mtree, "\n", -1);
    bool found_base = false;
    for (int i = 0; lines[i] != NULL; i++) {
        if (strstr(lines[i], "): esp_soc.uart") != NULL &&
            strstr(lines[i], "alias ") == NULL) {
            unsigned long long start = 0;
            unsigned long long end = 0;
            if (sscanf(lines[i], " %llx-%llx", &start, &end) == 2) {
                info.base = (uint32_t)start;
                found_base = true;
                break;
            }
        }
    }
    g_strfreev(lines);
    g_assert_true(found_base);

    if (strstr(qom, "/uart0 (esp_soc.uart)") != NULL) {
        info.layout = UART_LAYOUT_ESP32;
        info.xtal_hz = 40000000;
    } else if (strstr(qom, "/uart0 (esp32s3_soc.uart)") != NULL) {
        info.layout = UART_LAYOUT_ESP32S3;
        info.xtal_hz = 40000000;
    } else if (strstr(qom, "/uart0 (esp32c3_soc.uart)") != NULL) {
        info.layout = UART_LAYOUT_ESP32C3;
        info.xtal_hz = 40000000;
    } else {
        info.layout = UART_LAYOUT_ESP32C6;
        if (strstr(qom, "/uart0 (esp32c5_soc.uart)") != NULL) {
            info.xtal_hz = 48000000;
        } else if (strstr(qom, "/uart0 (esp32h2_soc.uart)") != NULL ||
                   strstr(qom, "/uart0 (esp32h4_soc.uart)") != NULL) {
            info.xtal_hz = 32000000;
        } else {
            info.xtal_hz = 40000000;
        }
    }

    return info;
}

static uint32_t uart_rxfifo_cnt(QTestState *qts, uint32_t base)
{
    return FIELD_EX32(esp_reg_readl(qts, base, A_UART_STATUS),
                      UART_STATUS, RXFIFO_CNT);
}

static uint32_t uart_int_raw(QTestState *qts, uint32_t base)
{
    return esp_reg_readl(qts, base, A_UART_INT_RAW);
}

static void uart_send_bytes(QTestState *qts, int sock_fd,
                            const uint8_t *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(sock_fd, buf + off, len - off, 0);
        g_assert_cmpint(n, >, 0);
        off += (size_t)n;
    }
    /* Let QEMU's main loop read the chardev socket */
    qtest_clock_step(qts, 0);
}

static void uart_wait_rx_cnt(QTestState *qts, uint32_t base, uint32_t expected)
{
    for (int i = 0; i < 200; i++) {
        if (uart_rxfifo_cnt(qts, base) >= expected) {
            return;
        }
        qtest_clock_step(qts, 0);
        g_usleep(1000);
    }
    g_assert_cmpuint(uart_rxfifo_cnt(qts, base), ==, expected);
}

static void uart_wait_ovf(QTestState *qts, uint32_t base)
{
    for (int i = 0; i < 200; i++) {
        if (uart_int_raw(qts, base) & R_UART_INT_RAW_RXFIFO_OVF_MASK) {
            return;
        }
        qtest_clock_step(qts, 500000); /* 500 us */
        g_usleep(1000);
    }
    g_assert_true((uart_int_raw(qts, base) & R_UART_INT_RAW_RXFIFO_OVF_MASK) != 0);
}

static void uart_set_full_thr(QTestState *qts, const UartInfo *u, uint32_t thr)
{
    uint32_t val;
    switch (u->layout) {
    case UART_LAYOUT_ESP32:
        val = FIELD_DP32(0, UART_CONF1, RXFIFO_FULL_THRD, thr);
        val = FIELD_DP32(val, UART_CONF1, TXFIFO_EMPTY_THRD, 96);
        break;
    case UART_LAYOUT_ESP32S3:
        val = FIELD_DP32(0, ESP32S3_UART_CONF1, RXFIFO_FULL_THRHD, thr);
        val = FIELD_DP32(val, ESP32S3_UART_CONF1, TXFIFO_EMPTY_THRHD, 96);
        break;
    case UART_LAYOUT_ESP32C3:
        val = FIELD_DP32(0, ESP32C3_UART_CONF1, RXFIFO_FULL_THRHD, thr);
        val = FIELD_DP32(val, ESP32C3_UART_CONF1, TXFIFO_EMPTY_THRHD, 96);
        break;
    case UART_LAYOUT_ESP32C6:
        val = FIELD_DP32(0, ESP32C6_UART_CONF1, RXFIFO_FULL_THRHD, thr);
        val = FIELD_DP32(val, ESP32C6_UART_CONF1, TXFIFO_EMPTY_THRHD,
                         UART_TXFIFO_EMPTY_THRHD_DEFAULT);
        break;
    default:
        g_assert_not_reached();
    }
    esp_reg_writel(qts, u->base, A_UART_CONF1, val);
}

static void uart_set_tout(QTestState *qts, const UartInfo *u,
                          bool enable, uint32_t bit_times)
{
    switch (u->layout) {
    case UART_LAYOUT_ESP32: {
        /* ESP32 TOUT_THRD is in units of 8 bit times */
        uint32_t val = FIELD_DP32(0, UART_CONF1, RXFIFO_FULL_THRD, 96);
        val = FIELD_DP32(val, UART_CONF1, TXFIFO_EMPTY_THRD, 96);
        val = FIELD_DP32(val, UART_CONF1, TOUT_THRD, (bit_times + 7) / 8);
        val = FIELD_DP32(val, UART_CONF1, TOUT_EN, enable ? 1 : 0);
        esp_reg_writel(qts, u->base, A_UART_CONF1, val);
        break;
    }
    case UART_LAYOUT_ESP32S3: {
        uint32_t mem = FIELD_DP32(0, ESP32S3_UART_MEM_CONF,
                                  RX_TOUT_THRHD, bit_times);
        esp_reg_writel(qts, u->base, A_ESP32S3_UART_MEM_CONF, mem);
        uint32_t conf1 = FIELD_DP32(0, ESP32S3_UART_CONF1,
                                    RXFIFO_FULL_THRHD, 96);
        conf1 = FIELD_DP32(conf1, ESP32S3_UART_CONF1, TXFIFO_EMPTY_THRHD, 96);
        conf1 = FIELD_DP32(conf1, ESP32S3_UART_CONF1,
                           RX_TOUT_EN, enable ? 1 : 0);
        esp_reg_writel(qts, u->base, A_ESP32S3_UART_CONF1, conf1);
        break;
    }
    case UART_LAYOUT_ESP32C3: {
        uint32_t mem = FIELD_DP32(0, ESP32C3_UART_MEM_CONF,
                                  RX_TOUT_THRHD, bit_times);
        esp_reg_writel(qts, u->base, A_ESP32C3_UART_MEM_CONF, mem);
        uint32_t conf1 = FIELD_DP32(0, ESP32C3_UART_CONF1,
                                    RXFIFO_FULL_THRHD, 96);
        conf1 = FIELD_DP32(conf1, ESP32C3_UART_CONF1, TXFIFO_EMPTY_THRHD, 96);
        conf1 = FIELD_DP32(conf1, ESP32C3_UART_CONF1,
                           RX_TOUT_EN, enable ? 1 : 0);
        esp_reg_writel(qts, u->base, A_ESP32C3_UART_CONF1, conf1);
        break;
    }
    case UART_LAYOUT_ESP32C6: {
        uint32_t tout = FIELD_DP32(0, ESP32C6_UART_TOUT_CONF,
                                   RX_TOUT_THRHD, bit_times);
        tout = FIELD_DP32(tout, ESP32C6_UART_TOUT_CONF,
                          RX_TOUT_EN, enable ? 1 : 0);
        esp_reg_writel(qts, u->base, A_ESP32C6_UART_TOUT_CONF, tout);
        /* Writing CONF1 (bit 21 clear) or MEM_CONF (0) must not clobber TOUT */
        uart_set_full_thr(qts, u, UART_RXFIFO_FULL_THRHD_DEFAULT);
        esp_reg_writel(qts, u->base, A_ESP32C6_UART_MEM_CONF, 0);
        break;
    }
    default:
        g_assert_not_reached();
    }
}

static void uart_reset_rxfifo(QTestState *qts, const UartInfo *u)
{
    uint32_t rst_mask = (u->layout == UART_LAYOUT_ESP32C6)
                        ? R_ESP32C6_UART_CONF0_SYNC_RXFIFO_RST_MASK
                        : R_UART_CONF0_RXFIFO_RST_MASK;
    esp_reg_writel(qts, u->base, A_UART_CONF0, rst_mask);
    esp_reg_writel(qts, u->base, A_UART_CONF0, 0);
    esp_reg_writel(qts, u->base, A_UART_INT_CLR, 0xffffffff);
}

static void test_uart_threshold_reset(const void *data)
{
    const char *machine = data;
    int sock_fd = -1;
    g_autofree char *args = g_strdup_printf("-machine %s", machine);
    QTestState *qts = qtest_init_with_serial(args, &sock_fd);
    UartInfo u = discover_uart0(qts);

    /*
     * After reset (and after an INT_CLR write like IDF's uart_param_config),
     * RXFIFO_FULL must read 0 with an empty FIFO because the threshold resets
     * to 96, not 0.
     */
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, 0xffffffff);
    g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 0);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                     ==, 0);

    /* 95 bytes stay below the default threshold of 96; the 96th triggers FULL */
    uint8_t buf[96];
    for (size_t i = 0; i < sizeof(buf); i++) {
        buf[i] = (uint8_t)i;
    }
    uart_send_bytes(qts, sock_fd, buf, 95);
    uart_wait_rx_cnt(qts, u.base, 95);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                     ==, 0);

    uart_send_bytes(qts, sock_fd, &buf[95], 1);
    uart_wait_rx_cnt(qts, u.base, 96);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                     !=, 0);

    /* Explicit threshold 0 raises RXFIFO_FULL even on an empty FIFO */
    uart_reset_rxfifo(qts, &u);
    uart_set_full_thr(qts, &u, 0);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                     !=, 0);

    /* System reset restores the default threshold so empty FIFO reads 0 again */
    esp_qtest_system_reset(qts);
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, 0xffffffff);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                     ==, 0);

    close(sock_fd);
    qtest_quit(qts);
}

static void test_uart_rx_timeout(const void *data)
{
    const char *machine = data;
    int sock_fd = -1;
    g_autofree char *args = g_strdup_printf("-machine %s", machine);
    QTestState *qts = qtest_init_with_serial(args, &sock_fd);
    UartInfo u = discover_uart0(qts);

    /* Enable RX timeout at 100 bit times (~868 us at 115200 baud) */
    uart_set_tout(qts, &u, true, 100);
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, 0xffffffff);

    const uint8_t msg[5] = { 0x10, 0x20, 0x30, 0x40, 0x50 };
    uart_send_bytes(qts, sock_fd, msg, sizeof(msg));
    uart_wait_rx_cnt(qts, u.base, sizeof(msg));

    /* Not fired before timeout elapses */
    qtest_clock_step(qts, 400000); /* 400 us */
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_TOUT_MASK,
                     ==, 0);

    /* Fires after timeout elapses */
    qtest_clock_step(qts, 2000000); /* +2 ms */
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_TOUT_MASK,
                     !=, 0);

    /* Clearing INT_CLR deasserts RXFIFO_TOUT */
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, R_UART_INT_CLR_RXFIFO_TOUT_MASK);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_TOUT_MASK,
                     ==, 0);

    /* Disabling RX timeout prevents it from firing on subsequent data */
    uart_set_tout(qts, &u, false, 100);
    uart_send_bytes(qts, sock_fd, msg, sizeof(msg));
    uart_wait_rx_cnt(qts, u.base, 2 * sizeof(msg));
    qtest_clock_step(qts, 10000000); /* 10 ms */
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_TOUT_MASK,
                     ==, 0);

    /* On C6 layout, verify 8-bit CONF1 RXFIFO_FULL threshold */
    if (u.layout == UART_LAYOUT_ESP32C6) {
        uart_reset_rxfifo(qts, &u);
        uart_set_full_thr(qts, &u, 12);
        uint8_t b[12] = { 0 };
        uart_send_bytes(qts, sock_fd, b, 11);
        uart_wait_rx_cnt(qts, u.base, 11);
        g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                         ==, 0);
        uart_send_bytes(qts, sock_fd, &b[11], 1);
        uart_wait_rx_cnt(qts, u.base, 12);
        g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_FULL_MASK,
                         !=, 0);
    }

    close(sock_fd);
    qtest_quit(qts);
}

static void test_uart_rx_overflow(const void *data)
{
    const char *machine = data;
    int sock_fd = -1;
    g_autofree char *args = g_strdup_printf(
        "-machine %s -global driver=esp_soc.uart,property=rx-overflow,value=on",
        machine);
    QTestState *qts = qtest_init_with_serial(args, &sock_fd);
    UartInfo u = discover_uart0(qts);

    uint8_t buf[133];
    for (size_t i = 0; i < sizeof(buf); i++) {
        buf[i] = (uint8_t)i;
    }

    /* Send 128 bytes: full on pre-C6, 4 free SRAM slots left on C6 layout */
    uart_send_bytes(qts, sock_fd, buf, 128);
    uart_wait_rx_cnt(qts, u.base, 128);
    g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 128);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_OVF_MASK,
                     ==, 0);

    /* Advance past the 128-byte throttle window (~11.1 ms at 115200 baud) */
    qtest_clock_step(qts, 20000000);

    if (u.layout == UART_LAYOUT_ESP32C6) {
        /* AFIFO holds first 4 bytes (0..3); RADDR=0x84, WADDR=0x80 */
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_MEM_RX_STATUS),
                        ==, 0x00010084);
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_AFIFO_STATUS),
                        ==, 0x00000006);

        /* Bytes 128..131 fill the remaining 4 SRAM slots without overflow */
        uart_send_bytes(qts, sock_fd, &buf[128], 4);
        uart_wait_rx_cnt(qts, u.base, 132);
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 132);
        g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_OVF_MASK,
                         ==, 0);
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_MEM_RX_STATUS),
                        ==, 0x00010884);

        /* 133rd byte overflows SRAM slot 4 while AFIFO keeps bytes 0..3 */
        qtest_clock_step(qts, 5000000);
        uart_send_bytes(qts, sock_fd, &buf[132], 1);
        uart_wait_ovf(qts, u.base);
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 132);
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_MEM_RX_STATUS),
                        ==, 0x00010a84);

        /* Partial drain (40 bytes): 0..3 from AFIFO, then 132, then 5..39 */
        uint8_t out[132];
        for (size_t i = 0; i < 40; i++) {
            out[i] = (uint8_t)esp_reg_readl(qts, u.base, A_UART_FIFO);
        }
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 92);
        g_assert_cmpuint(out[0], ==, 0);
        g_assert_cmpuint(out[1], ==, 1);
        g_assert_cmpuint(out[2], ==, 2);
        g_assert_cmpuint(out[3], ==, 3);
        g_assert_cmpuint(out[4], ==, 132);
        g_assert_cmpuint(out[5], ==, 5);
        g_assert_cmpuint(out[39], ==, 39);
        /* RADDR advanced by 40 from 0x84 -> 0xac; WADDR stays 0x85 */
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_MEM_RX_STATUS),
                        ==, 0x00010aac);

        /* Drain remaining 92 bytes (40..131) */
        for (size_t i = 40; i < sizeof(out); i++) {
            out[i] = (uint8_t)esp_reg_readl(qts, u.base, A_UART_FIFO);
        }
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 0);
        g_assert_cmpuint(out[40], ==, 40);
        g_assert_cmpuint(out[131], ==, 131);

        /* RXFIFO_RST resets SRAM pointers and AFIFO status */
        uart_reset_rxfifo(qts, &u);
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 0);
        g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_RXFIFO_OVF_MASK,
                         ==, 0);
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_MEM_RX_STATUS),
                        ==, 0x00010080);
        g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_AFIFO_STATUS),
                        ==, 0x0000000a);
    } else {
        /* 129th byte overflows slot 0 on ESP32 / ESP32-S3 / ESP32-C3 */
        uart_send_bytes(qts, sock_fd, &buf[128], 1);
        uart_wait_ovf(qts, u.base);
        g_assert_cmpuint(uart_rxfifo_cnt(qts, u.base), ==, 128);

        uint8_t first = (uint8_t)esp_reg_readl(qts, u.base, A_UART_FIFO);
        uint8_t second = (uint8_t)esp_reg_readl(qts, u.base, A_UART_FIFO);
        g_assert_cmpuint(first, ==, 128);
        g_assert_cmpuint(second, ==, 1);
    }

    close(sock_fd);
    qtest_quit(qts);
}

static void test_uart_tx_done(const void *data)
{
    const char *machine = data;
    int sock_fd = -1;
    g_autofree char *args = g_strdup_printf("-machine %s", machine);
    QTestState *qts = qtest_init_with_serial(args, &sock_fd);
    UartInfo u = discover_uart0(qts);

    /* TX_DONE resets to 0 and stays 0 after INT_CLR while TX FIFO is empty */
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     ==, 0);
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, 0xffffffff);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     ==, 0);

    /* Transmitting a byte raises TX_DONE and delivers the byte */
    esp_reg_writel(qts, u.base, A_UART_FIFO, 'Z');
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     !=, 0);
    uint8_t rx = 0;
    ssize_t n = recv(sock_fd, &rx, 1, 0);
    g_assert_cmpint(n, ==, 1);
    g_assert_cmpuint(rx, ==, 'Z');

    /* Clearing TX_DONE deasserts it and keeps it clear across other writes */
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, R_UART_INT_CLR_TX_DONE_MASK);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     ==, 0);
    esp_reg_writel(qts, u.base, A_UART_INT_ENA, R_UART_INT_ENA_TX_DONE_MASK);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     ==, 0);

    /* System reset clears a latched TX_DONE */
    esp_reg_writel(qts, u.base, A_UART_FIFO, 'Y');
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     !=, 0);
    esp_qtest_system_reset(qts);
    g_assert_cmpuint(uart_int_raw(qts, u.base) & R_UART_INT_RAW_TX_DONE_MASK,
                     ==, 0);

    close(sock_fd);
    qtest_quit(qts);
}

static void test_uart_autobaud(const void *data)
{
    const char *machine = data;
    int sock_fd = -1;
    g_autofree char *args = g_strdup_printf("-machine %s", machine);
    QTestState *qts = qtest_init_with_serial(args, &sock_fd);
    UartInfo u = discover_uart0(qts);

    if (u.layout != UART_LAYOUT_ESP32C6) {
        close(sock_fd);
        qtest_quit(qts);
        return;
    }

    /* Idle autobaud pulse counters read 0xfff and edge count reads 0 */
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP32C6_UART_RXD_CNT), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_LOWPULSE),
                    ==, 0xfff);
    g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_HIGHPULSE),
                    ==, 0xfff);

    /* Enable autobaud and replicate the ROM's baud-rate detection formula */
    esp_reg_writel(qts, u.base, A_ESP32C6_UART_CONF0_SYNC,
                   R_ESP32C6_UART_CONF0_SYNC_AUTOBAUD_EN_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP32C6_UART_RXD_CNT),
                     >, 127);

    uint32_t low =
        esp_reg_readl(qts, u.base, A_ESP32C6_UART_LOWPULSE) & 0xfff;
    uint32_t high =
        esp_reg_readl(qts, u.base, A_ESP32C6_UART_HIGHPULSE) & 0xfff;

    esp_reg_writel(qts, u.base, A_ESP32C6_UART_CONF0_SYNC, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP32C6_UART_RXD_CNT), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_LOWPULSE),
                    ==, 0xfff);
    g_assert_cmphex(esp_reg_readl(qts, u.base, A_ESP32C6_UART_HIGHPULSE),
                    ==, 0xfff);

    /*
     * ROM computes clkdiv_fixed4 = ((low + high) << 3) + 16 and writes the
     * integral and fractional fields to UART_CLKDIV. esptool estimates XTAL
     * as (115200 * div_int) and warns if it differs from nominal by > 1 MHz.
     */
    uint32_t div_fixed = ((low + high) << 3) + 16;
    uint32_t div_int = div_fixed >> 4;
    uint32_t div_frag = div_fixed & 0xf;
    uint64_t est_xtal = (uint64_t)div_int * 115200;
    uint64_t diff = est_xtal > u.xtal_hz ? est_xtal - u.xtal_hz
                                         : u.xtal_hz - est_xtal;
    g_assert_cmpuint(diff, <=, 1000000);

    uint32_t clkdiv_reg = FIELD_DP32(0, UART_CLKDIV, CLKDIV, div_int);
    clkdiv_reg = FIELD_DP32(clkdiv_reg, UART_CLKDIV, CLKDIV_FRAG, div_frag);
    esp_reg_writel(qts, u.base, A_UART_CLKDIV, clkdiv_reg);

    /*
     * Writing the autobaud divider must keep UART timing at ~115200 baud:
     * a 100-bit RX timeout (~868 us) must not fire at 400 us and must fire
     * by 2 ms.
     */
    uart_set_tout(qts, &u, true, 100);
    esp_reg_writel(qts, u.base, A_UART_INT_CLR, 0xffffffff);
    const uint8_t msg[4] = { 0xc0, 0x00, 0x08, 0x24 };
    uart_send_bytes(qts, sock_fd, msg, sizeof(msg));
    uart_wait_rx_cnt(qts, u.base, sizeof(msg));

    qtest_clock_step(qts, 400000);
    g_assert_cmpuint(uart_int_raw(qts, u.base) &
                     R_UART_INT_RAW_RXFIFO_TOUT_MASK, ==, 0);
    qtest_clock_step(qts, 2000000);
    g_assert_cmpuint(uart_int_raw(qts, u.base) &
                     R_UART_INT_RAW_RXFIFO_TOUT_MASK, !=, 0);

    close(sock_fd);
    qtest_quit(qts);
}

static void add_uart_tests(const char *mname)
{
    g_autofree char *thr_path =
        g_strdup_printf("/esp/uart/%s/threshold-reset", mname);
    g_autofree char *tout_path =
        g_strdup_printf("/esp/uart/%s/rx-timeout", mname);
    g_autofree char *ovf_path =
        g_strdup_printf("/esp/uart/%s/rx-overflow", mname);
    g_autofree char *tx_done_path =
        g_strdup_printf("/esp/uart/%s/tx-done", mname);
    g_autofree char *autobaud_path =
        g_strdup_printf("/esp/uart/%s/autobaud", mname);

    qtest_add_data_func_full(thr_path, g_strdup(mname),
                             test_uart_threshold_reset, g_free);
    qtest_add_data_func_full(tout_path, g_strdup(mname),
                             test_uart_rx_timeout, g_free);
    qtest_add_data_func_full(ovf_path, g_strdup(mname),
                             test_uart_rx_overflow, g_free);
    qtest_add_data_func_full(tx_done_path, g_strdup(mname),
                             test_uart_tx_done, g_free);
    qtest_add_data_func_full(autobaud_path, g_strdup(mname),
                             test_uart_autobaud, g_free);
}

static void register_uart_tests(void)
{
    esp_qtest_for_every_machine(add_uart_tests);
}

ESP_QTEST_SUITE(register_uart_tests)
