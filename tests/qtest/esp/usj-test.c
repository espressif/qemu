/*
 * QTest for ESP USB Serial/JTAG controller emulation.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/timer.h"
#include "hw/misc/esp_usj.h"
#include "esp-qtest.h"

#ifndef _WIN32
#include <sys/socket.h>
#include <sys/un.h>
#endif

typedef struct {
    bool present;
    uint32_t base;
    uint32_t uart_count;
} UsjInfo;

/*
 * Discover USJ MMIO base and UART count dynamically from HMP info mtree so the
 * suite automatically covers every USJ-capable ESP machine and skips ESP32.
 */
static UsjInfo discover_usj(QTestState *qts)
{
    UsjInfo info = { 0 };
    uint32_t uart_bases[16];
    g_autofree char *mtree = qtest_hmp(qts, "info mtree");
    char **lines = g_strsplit(mtree, "\n", -1);

    for (int i = 0; lines[i] != NULL; i++) {
        if (strstr(lines[i], "alias ") != NULL) {
            continue;
        }
        if (strstr(lines[i], "): " TYPE_ESP_USJ) != NULL) {
            unsigned long long start = 0;
            unsigned long long end = 0;
            if (sscanf(lines[i], " %llx-%llx", &start, &end) == 2) {
                info.present = true;
                info.base = (uint32_t)start;
            }
        } else if (strstr(lines[i], "): esp_soc.uart") != NULL) {
            unsigned long long start = 0;
            unsigned long long end = 0;
            if (sscanf(lines[i], " %llx-%llx", &start, &end) == 2) {
                bool seen = false;
                for (uint32_t j = 0; j < info.uart_count; j++) {
                    if (uart_bases[j] == (uint32_t)start) {
                        seen = true;
                        break;
                    }
                }
                if (!seen && info.uart_count < ARRAY_SIZE(uart_bases)) {
                    uart_bases[info.uart_count++] = (uint32_t)start;
                }
            }
        }
    }

    g_strfreev(lines);
    return info;
}

#ifndef _WIN32
static int create_unix_listener(char **sock_dir_out, char **sock_path_out)
{
    struct sockaddr_un addr = { 0 };
    int fd;

    *sock_dir_out = g_dir_make_tmp("qtest-usj-XXXXXX", NULL);
    g_assert_nonnull(*sock_dir_out);
    *sock_path_out = g_strdup_printf("%s/sock", *sock_dir_out);

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    g_assert_cmpint(fd, >=, 0);

    addr.sun_family = AF_UNIX;
    g_assert_cmpuint(strlen(*sock_path_out), <, sizeof(addr.sun_path));
    strcpy(addr.sun_path, *sock_path_out);

    g_assert_cmpint(bind(fd, (struct sockaddr *)&addr, sizeof(addr)), ==, 0);
    g_assert_cmpint(listen(fd, 1), ==, 0);
    return fd;
}

static int accept_unix_client(int listen_fd, char *sock_dir, char *sock_path)
{
    int conn_fd;

    do {
        conn_fd = accept(listen_fd, NULL, NULL);
    } while (conn_fd < 0 && errno == EINTR);

    close(listen_fd);
    unlink(sock_path);
    rmdir(sock_dir);
    g_assert_cmpint(conn_fd, >=, 0);
    return conn_fd;
}

static void usj_send_bytes(QTestState *qts, int sock_fd,
                           const uint8_t *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = send(sock_fd, buf + off, len - off, 0);
        g_assert_cmpint(n, >, 0);
        off += (size_t)n;
    }
    qtest_clock_step(qts, 0);
}

static void usj_recv_bytes(int sock_fd, uint8_t *buf, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t n = recv(sock_fd, buf + off, len - off, 0);
        g_assert_cmpint(n, >, 0);
        off += (size_t)n;
    }
}

static void usj_wait_rx_cnt(QTestState *qts, uint32_t base, uint32_t expected)
{
    for (int i = 0; i < 200; i++) {
        uint32_t st = esp_reg_readl(qts, base, A_ESP_USJ_OUT_EP1_ST);
        if (FIELD_EX32(st, ESP_USJ_OUT_EP1_ST, REC_DATA_CNT) >= expected) {
            return;
        }
        qtest_clock_step(qts, 0);
        g_usleep(1000);
    }
    uint32_t st = esp_reg_readl(qts, base, A_ESP_USJ_OUT_EP1_ST);
    g_assert_cmpuint(FIELD_EX32(st, ESP_USJ_OUT_EP1_ST, REC_DATA_CNT),
                     ==, expected);
}
#endif /* !_WIN32 */

static void test_usj_disconnected(const void *data)
{
    const char *machine = data;
    QTestState *qts = qtest_initf("-machine %s", machine);
    UsjInfo u = discover_usj(qts);

    if (!u.present) {
        qtest_quit(qts);
        return;
    }

    uint32_t ep1_conf = esp_reg_readl(qts, u.base, A_ESP_USJ_EP1_CONF);
    g_assert_cmpuint(FIELD_EX32(ep1_conf, ESP_USJ_EP1_CONF,
                                SERIAL_IN_EP_DATA_FREE), ==, 1);
    g_assert_cmpuint(FIELD_EX32(ep1_conf, ESP_USJ_EP1_CONF,
                                SERIAL_OUT_EP_DATA_AVAIL), ==, 0);

    uint32_t in_st = esp_reg_readl(qts, u.base, A_ESP_USJ_IN_EP1_ST);
    g_assert_cmpuint(FIELD_EX32(in_st, ESP_USJ_IN_EP1_ST, STATE), ==, 1);

    uint32_t int_raw = esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW);
    g_assert_cmpuint(int_raw & R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK, !=, 0);
    g_assert_cmpuint(int_raw & R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);

    /* Without an attached host chardev, SOF must not advance */
    qtest_clock_step(qts, 10 * SCALE_MS);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);

    qtest_quit(qts);
}

#ifndef _WIN32
static void test_usj_chardev_io_and_sof(const void *data)
{
    const char *machine = data;
    g_autofree char *sock_dir = NULL;
    g_autofree char *sock_path = NULL;
    int listen_fd = create_unix_listener(&sock_dir, &sock_path);

    QTestState *qts = qtest_initf(
        "-machine %s -chardev socket,id=usj,path=%s "
        "-global driver=" TYPE_ESP_USJ ",property=chardev,value=usj",
        machine, sock_path);
    UsjInfo u = discover_usj(qts);

    if (!u.present) {
        close(listen_fd);
        unlink(sock_path);
        rmdir(sock_dir);
        qtest_quit(qts);
        return;
    }

    int conn_fd = accept_unix_client(listen_fd, sock_dir, sock_path);

    /* SOF fires every 1 ms on virtual clock and wraps at 11 bits (2048) */
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);

    qtest_clock_step(qts, 500 * SCALE_US);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);

    qtest_clock_step(qts, 500 * SCALE_US);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 1);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, !=, 0);

    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_ENA, R_ESP_USJ_INT_RAW_SOF_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, !=, 0);

    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR, R_ESP_USJ_INT_RAW_SOF_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);

    qtest_clock_step(qts, 5 * SCALE_MS);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 6);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, !=, 0);

    qtest_clock_step(qts, 2042 * SCALE_MS);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);

    /* TX via EP1_REG + WR_DONE flush */
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_ENA,
                   R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK);
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR,
                   R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK |
                   R_ESP_USJ_INT_RAW_IN_TOKEN_REC_IN_EP1_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST), ==, 0);

    const char msg[] = "HELLO";
    for (size_t i = 0; i < 5; i++) {
        esp_reg_writel(qts, u.base, A_ESP_USJ_EP1, (uint8_t)msg[i]);
    }
    uint32_t in_st = esp_reg_readl(qts, u.base, A_ESP_USJ_IN_EP1_ST);
    g_assert_cmpuint(FIELD_EX32(in_st, ESP_USJ_IN_EP1_ST, STATE), ==, 1);
    g_assert_cmpuint(FIELD_EX32(in_st, ESP_USJ_IN_EP1_ST, WR_ADDR), ==, 5);
    g_assert_cmpuint(FIELD_EX32(in_st, ESP_USJ_IN_EP1_ST, RD_ADDR), ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK, ==, 0);

    uint8_t tx_got[5] = { 0 };
    usj_recv_bytes(conn_fd, tx_got, sizeof(tx_got));
    g_assert_cmpmem(tx_got, sizeof(tx_got), msg, 5);

    esp_reg_writel(qts, u.base, A_ESP_USJ_EP1_CONF,
                   R_ESP_USJ_EP1_CONF_WR_DONE_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK, !=, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_IN_TOKEN_REC_IN_EP1_MASK, !=, 0);
    in_st = esp_reg_readl(qts, u.base, A_ESP_USJ_IN_EP1_ST);
    g_assert_cmpuint(FIELD_EX32(in_st, ESP_USJ_IN_EP1_ST, RD_ADDR), ==, 5);

    /* 64-byte write auto-flushes and raises SERIAL_IN_EMPTY */
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR,
                   R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK);
    uint8_t pkt[ESP_USJ_FIFO_SIZE];
    uint8_t pkt_got[ESP_USJ_FIFO_SIZE] = { 0 };
    for (size_t i = 0; i < sizeof(pkt); i++) {
        pkt[i] = (uint8_t)(0x40 + i);
        esp_reg_writel(qts, u.base, A_ESP_USJ_EP1, pkt[i]);
    }
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK, !=, 0);
    usj_recv_bytes(conn_fd, pkt_got, sizeof(pkt_got));
    g_assert_cmpmem(pkt_got, sizeof(pkt_got), pkt, sizeof(pkt));

    /* RX burst >64 bytes arrives in 64 + 16 byte chunks without loss */
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_ENA,
                   R_ESP_USJ_INT_RAW_SERIAL_OUT_RECV_PKT_MASK);
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR, 0xffffffff);

    uint8_t rx_sent[80];
    for (size_t i = 0; i < sizeof(rx_sent); i++) {
        rx_sent[i] = (uint8_t)(i ^ 0x5a);
    }
    usj_send_bytes(qts, conn_fd, rx_sent, sizeof(rx_sent));
    usj_wait_rx_cnt(qts, u.base, ESP_USJ_FIFO_SIZE);

    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_EP1_CONF) &
                     R_ESP_USJ_EP1_CONF_SERIAL_OUT_EP_DATA_AVAIL_MASK, !=, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SERIAL_OUT_RECV_PKT_MASK, !=, 0);

    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR,
                   R_ESP_USJ_INT_RAW_SERIAL_OUT_RECV_PKT_MASK);
    for (size_t i = 0; i < ESP_USJ_FIFO_SIZE; i++) {
        uint8_t b = (uint8_t)esp_reg_readl(qts, u.base, A_ESP_USJ_EP1);
        g_assert_cmpuint(b, ==, rx_sent[i]);
    }

    usj_wait_rx_cnt(qts, u.base, sizeof(rx_sent) - ESP_USJ_FIFO_SIZE);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ST) &
                     R_ESP_USJ_INT_RAW_SERIAL_OUT_RECV_PKT_MASK, !=, 0);
    for (size_t i = ESP_USJ_FIFO_SIZE; i < sizeof(rx_sent); i++) {
        uint8_t b = (uint8_t)esp_reg_readl(qts, u.base, A_ESP_USJ_EP1);
        g_assert_cmpuint(b, ==, rx_sent[i]);
    }
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_EP1_CONF) &
                     R_ESP_USJ_EP1_CONF_SERIAL_OUT_EP_DATA_AVAIL_MASK, ==, 0);

    /* Closing the host socket stops SOF frames */
    close(conn_fd);
    for (int i = 0; i < 50; i++) {
        qtest_clock_step(qts, 0);
        g_usleep(1000);
    }
    esp_reg_writel(qts, u.base, A_ESP_USJ_INT_CLR, R_ESP_USJ_INT_RAW_SOF_MASK);
    uint32_t frame_before = esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM);
    qtest_clock_step(qts, 10 * SCALE_MS);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW) &
                     R_ESP_USJ_INT_RAW_SOF_MASK, ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM),
                     ==, frame_before);

    /* System reset restores register defaults */
    esp_qtest_system_reset(qts);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_RAW),
                     ==, R_ESP_USJ_INT_RAW_SERIAL_IN_EMPTY_MASK);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_INT_ENA), ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 0);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_IN_EP1_ST), ==, 1);

    qtest_quit(qts);
}

static void test_usj_serial_slot(const void *data)
{
    const char *machine = data;
    QTestState *probe = qtest_initf("-machine %s", machine);
    UsjInfo u = discover_usj(probe);
    qtest_quit(probe);

    if (!u.present) {
        return;
    }

    g_autofree char *sock_dir = NULL;
    g_autofree char *sock_path = NULL;
    int listen_fd = create_unix_listener(&sock_dir, &sock_path);

    GString *args = g_string_new(NULL);
    g_string_append_printf(args, "-machine %s", machine);
    for (uint32_t i = 0; i < u.uart_count; i++) {
        g_string_append(args, " -serial null");
    }
    g_string_append_printf(args, " -serial unix:%s", sock_path);

    QTestState *qts = qtest_init(args->str);
    g_string_free(args, true);
    int conn_fd = accept_unix_client(listen_fd, sock_dir, sock_path);

    /* Verify SOF and bidirectional I/O work via -serial slot UART_COUNT */
    qtest_clock_step(qts, 2 * SCALE_MS);
    g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_FRAM_NUM), ==, 2);

    const uint8_t tx[3] = { 'U', 'S', 'J' };
    for (size_t i = 0; i < sizeof(tx); i++) {
        esp_reg_writel(qts, u.base, A_ESP_USJ_EP1, tx[i]);
    }
    esp_reg_writel(qts, u.base, A_ESP_USJ_EP1_CONF,
                   R_ESP_USJ_EP1_CONF_WR_DONE_MASK);
    uint8_t tx_got[3] = { 0 };
    usj_recv_bytes(conn_fd, tx_got, sizeof(tx_got));
    g_assert_cmpmem(tx_got, sizeof(tx_got), tx, sizeof(tx));

    const uint8_t rx[3] = { 'A', 'C', 'K' };
    usj_send_bytes(qts, conn_fd, rx, sizeof(rx));
    usj_wait_rx_cnt(qts, u.base, sizeof(rx));
    for (size_t i = 0; i < sizeof(rx); i++) {
        g_assert_cmpuint(esp_reg_readl(qts, u.base, A_ESP_USJ_EP1), ==, rx[i]);
    }

    close(conn_fd);
    qtest_quit(qts);
}
#endif /* !_WIN32 */

static void add_usj_tests(const char *mname)
{
    g_autofree char *disc_path =
        g_strdup_printf("/esp/usj/%s/disconnected", mname);

    qtest_add_data_func_full(disc_path, g_strdup(mname),
                             test_usj_disconnected, g_free);
#ifndef _WIN32
    g_autofree char *io_path =
        g_strdup_printf("/esp/usj/%s/chardev-io-and-sof", mname);
    g_autofree char *slot_path =
        g_strdup_printf("/esp/usj/%s/serial-slot", mname);

    qtest_add_data_func_full(io_path, g_strdup(mname),
                             test_usj_chardev_io_and_sof, g_free);
    qtest_add_data_func_full(slot_path, g_strdup(mname),
                             test_usj_serial_slot, g_free);
#endif
}

static void register_usj_tests(void)
{
    esp_qtest_for_every_machine(add_usj_tests);
}

ESP_QTEST_SUITE(register_usj_tests)
