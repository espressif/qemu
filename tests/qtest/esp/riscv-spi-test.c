/*
 * QTest for the flash read encodings of SPI1 on the RISC-V chips.
 *
 * The emulated flash counts whole bytes after the command: address, mode,
 * dummy. The controller counts the address phase in bits and the dummy phase
 * in clock cycles, and the guests split the mode byte between them in four
 * ways:
 *
 * - The ROM of ESP32-C6, H2, C5, C61, P4 and H4 reads in DIO with 28 address
 *   bits and 2 dummy cycles, and in QIO with a 32-bit address phase, whose
 *   last byte is WB_MODE, and 4 dummy cycles.
 * - IDF on ESP32-C3 and ESP32-P4 keeps a 24-bit address and sends the mode
 *   bits in the dummy phase.
 * - IDF on ESP32-C6 and ESP32-H2 sends a 32-bit address phase, as the ROM
 *   does in QIO.
 * - IDF on ESP32-C5, C61 and H4 keeps a 24-bit address and sets WB_MODE_EN,
 *   which adds a phase for the mode bits.
 *
 * Every word of the flash image holds its own offset, so the data of a read
 * tells which offset the flash took it from.
 *
 * The ROM values were recorded from the ROM images in pc-bios, and the ROM
 * read was compared with ESP32-C6, H2, C5 and P4 chips. ESP32-C61 and ESP32-H4
 * are not confirmed on hardware: their ROM images program the same values as
 * the one of ESP32-C5, and their cases follow that chip.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "hw/ssi/esp32c3_spi.h"
#include "esp-qtest.h"

#include <glib/gstdio.h>

#define CMD_READ_DIO    0xbb
#define CMD_READ_QIO    0xeb

#define DIO             R_SPI_MEM_CTRL_FREAD_DIO_MASK
#define QIO             R_SPI_MEM_CTRL_FREAD_QIO_MASK
/* An 8-bit mode phase, as spimem_flash_ll_wb_mode_enable programs it */
#define WB_MODE_PHASE   (R_SPI_MEM_RD_STATUS_WB_MODE_EN_MASK | \
                         (7 << R_SPI_MEM_RD_STATUS_WB_MODE_BITLEN_SHIFT))
#define ADDR_4BYTE      R_SPI_MEM_CACHE_FCTRL_CACHE_USR_ADDR_4BYTE_MASK

/* The address every case reads, and where a wrong encoding lands instead */
#define READ_ADDR       0x012344
#define ONE_BYTE_LATE   (READ_ADDR + 1)
#define SHIFTED_ADDR    (READ_ADDR >> 8)

typedef struct {
    uint32_t cmd;
    uint32_t addr_bits;
    uint32_t dummy_cycles;
    uint32_t ctrl;
    uint32_t rd_status;
    uint32_t cache_fctrl;
} SpiRead;

typedef struct {
    const char *name;
    const char *machines[7];
    SpiRead read;
    uint32_t data_off;
    unsigned flash_mb;
} ReadCase;

#define ROM_DIO         { CMD_READ_DIO, 28, 2, DIO }
#define ROM_QIO         { CMD_READ_QIO, 32, 4, QIO }
#define ROM_CHIPS       { "esp32c6", "esp32h2", "esp32c5", "esp32c61", \
                          "esp32p4", "esp32h4" }
#define WB_MODE_CHIPS   { "esp32c5", "esp32c61", "esp32h4" }

static const ReadCase read_cases[] = {
    /* The ROM */
    { "rom-dio", ROM_CHIPS, ROM_DIO, READ_ADDR },
    { "rom-qio", ROM_CHIPS, ROM_QIO, READ_ADDR },
    /* A cycle added for input delay does not become a byte */
    { "rom-dio-extra-cycle", { "esp32c6" },
      { CMD_READ_DIO, 28, 3, DIO }, READ_ADDR },

    /* IDF, mode bits in the dummy phase */
    { "idf-dummy-out-dio", { "esp32c3", "esp32p4" },
      { CMD_READ_DIO, 24, 4, DIO }, READ_ADDR },
    { "idf-dummy-out-qio", { "esp32c3", "esp32p4" },
      { CMD_READ_QIO, 24, 6, QIO }, READ_ADDR },

    /* IDF, mode bits in the address phase */
    { "idf-addr-mode-dio", { "esp32c6", "esp32h2" },
      { CMD_READ_DIO, 32, 0, DIO }, READ_ADDR },
    { "idf-addr-mode-qio", { "esp32c6", "esp32h2" },
      { CMD_READ_QIO, 32, 4, QIO }, READ_ADDR },

    /* IDF, mode bits in the phase of WB_MODE_EN */
    { "idf-wb-mode-dio", WB_MODE_CHIPS,
      { CMD_READ_DIO, 24, 0, DIO, WB_MODE_PHASE }, READ_ADDR },
    { "idf-wb-mode-qio", WB_MODE_CHIPS,
      { CMD_READ_QIO, 24, 4, QIO, WB_MODE_PHASE }, READ_ADDR },

    /*
     * With CACHE_USR_ADDR_4BYTE the 32-bit phase is an address and WB_MODE
     * stays out of it. The flash takes 3 address bytes, so it reads from the
     * address shifted by one byte.
     */
    { "addr-4byte", { "esp32c6", "esp32c5" },
      { CMD_READ_QIO, 32, 4, QIO, 0, ADDR_4BYTE }, SHIFTED_ADDR },

    /*
     * esp_flash_read leaves WB_MODE_EN set on ESP32-C5. A ROM read then
     * sends its own mode bits and that phase too, and the data starts one
     * byte late. An ESP32-C5 v1.0 does the same.
     */
    { "rom-dio-after-wb-mode", WB_MODE_CHIPS,
      { CMD_READ_DIO, 28, 2, DIO, WB_MODE_PHASE }, ONE_BYTE_LATE },
    { "rom-qio-after-wb-mode", WB_MODE_CHIPS,
      { CMD_READ_QIO, 32, 4, QIO, WB_MODE_PHASE }, ONE_BYTE_LATE },

    /* The flash model follows the image size: gd25q64, then is25lp128 */
    { "rom-dio-8mb", { "esp32c6" }, ROM_DIO, READ_ADDR, 8 },
    { "rom-qio-8mb", { "esp32c6" }, ROM_QIO, READ_ADDR, 8 },
    { "rom-dio-16mb", { "esp32c6" }, ROM_DIO, READ_ADDR, 16 },
    { "rom-qio-16mb", { "esp32c6" }, ROM_QIO, READ_ADDR, 16 },
};

static uint32_t spi1_base(const char *machine)
{
    static const struct {
        const char *machine;
        uint32_t base;
    } bases[] = {
        { "esp32c3", 0x60002000 },
        { "esp32c6", 0x60003000 },
        { "esp32h2", 0x60003000 },
        { "esp32c5", 0x60003000 },
        { "esp32c61", 0x60003000 },
        { "esp32p4", 0x5008d000 },
        { "esp32h4", 0x60099000 },
    };

    for (size_t i = 0; i < ARRAY_SIZE(bases); i++) {
        if (g_str_equal(machine, bases[i].machine)) {
            return bases[i].base;
        }
    }
    g_assert_not_reached();
}

static uint8_t flash_byte(uint32_t off)
{
    return (off & ~3u) >> (8 * (off & 3));
}

/* The 8 bytes at off, as SPI_MEM_W0 and SPI_MEM_W1 return them */
static uint64_t flash_data(uint32_t off)
{
    uint64_t value = 0;

    for (int i = 0; i < 8; i++) {
        value |= (uint64_t)flash_byte(off + i) << (8 * i);
    }
    return value;
}

/*
 * Start a machine on a flash image of the given size. The image is unlinked
 * as soon as QEMU has it open, so no test leaves a file behind.
 */
static QTestState *start_machine(const char *machine, unsigned flash_mb)
{
    const size_t size = (flash_mb ? flash_mb : 4) * MiB;
    g_autofree uint32_t *image = g_malloc(size);
    g_autofree char *path = NULL;
    g_autoptr(GError) err = NULL;
    QTestState *qts;
    int fd;

    for (size_t off = 0; off < size; off += 4) {
        image[off / 4] = cpu_to_le32(off);
    }

    fd = g_file_open_tmp("esp-riscv-spi-XXXXXX.bin", &path, &err);
    g_assert_no_error(err);
    g_assert_cmpint(qemu_write_full(fd, image, size), ==, size);
    close(fd);

    qts = qtest_initf("-machine %s -drive file=%s,if=mtd,format=raw,readonly=on",
                      machine, path);
    g_unlink(path);
    return qts;
}

/* Program the command as the guests do, and return the 8 bytes read */
static uint64_t spi_read(QTestState *qts, uint32_t base, const SpiRead *r)
{
    uint32_t user = R_SPI_MEM_USER_USR_COMMAND_MASK |
                    R_SPI_MEM_USER_USR_ADDR_MASK |
                    R_SPI_MEM_USER_USR_MISO_MASK;
    uint32_t user1 = 0;
    uint32_t user2 = 0;
    uint64_t data;

    user1 = FIELD_DP32(user1, SPI_MEM_USER1, USR_ADDR_BITLEN, r->addr_bits - 1);
    if (r->dummy_cycles > 0) {
        user |= R_SPI_MEM_USER_USR_DUMMY_MASK;
        user1 = FIELD_DP32(user1, SPI_MEM_USER1, USR_DUMMY_CYCLELEN,
                           r->dummy_cycles - 1);
    }
    user2 = FIELD_DP32(user2, SPI_MEM_USER2, USR_COMMAND_BITLEN, 7);
    user2 = FIELD_DP32(user2, SPI_MEM_USER2, USR_COMMAND_VALUE, r->cmd);

    esp_reg_writel(qts, base, A_SPI_MEM_CTRL, r->ctrl);
    esp_reg_writel(qts, base, A_SPI_MEM_ADDR, READ_ADDR);
    esp_reg_writel(qts, base, A_SPI_MEM_USER, user);
    esp_reg_writel(qts, base, A_SPI_MEM_USER1, user1);
    esp_reg_writel(qts, base, A_SPI_MEM_USER2, user2);
    esp_reg_writel(qts, base, A_SPI_MEM_MISO_DLEN, 63);
    esp_reg_writel(qts, base, A_SPI_MEM_CMD, R_SPI_MEM_CMD_USR_MASK);

    data = esp_reg_readl(qts, base, A_SPI_MEM_W1);
    return data << 32 | esp_reg_readl(qts, base, A_SPI_MEM_W0);
}

typedef struct {
    const ReadCase *c;
    const char *machine;
} ReadTest;

static void test_read(const void *data)
{
    const ReadTest *t = data;
    const uint32_t base = spi1_base(t->machine);
    QTestState *qts = start_machine(t->machine, t->c->flash_mb);

    esp_reg_writel(qts, base, A_SPI_MEM_RD_STATUS, t->c->read.rd_status);
    esp_reg_writel(qts, base, A_SPI_MEM_CACHE_FCTRL, t->c->read.cache_fctrl);
    g_assert_cmphex(spi_read(qts, base, &t->c->read), ==,
                    flash_data(t->c->data_off));
    qtest_quit(qts);
}

/*
 * A guest reset returns every register to its power-on value. The ROM read
 * that follows does not touch SPI_MEM_RD_STATUS or SPI_MEM_CACHE_FCTRL, so it
 * depends on them.
 */
static void test_reset(const void *data)
{
    const char *machine = data;
    const uint32_t base = spi1_base(machine);
    const SpiRead rom_dio = ROM_DIO;
    QTestState *qts = start_machine(machine, 0);

    /* What esp_flash_read leaves behind after a QIO read, and more */
    esp_reg_writel(qts, base, A_SPI_MEM_CTRL, QIO);
    esp_reg_writel(qts, base, A_SPI_MEM_RD_STATUS, WB_MODE_PHASE);
    esp_reg_writel(qts, base, A_SPI_MEM_CACHE_FCTRL, ADDR_4BYTE);
    esp_reg_writel(qts, base, A_SPI_MEM_ADDR, READ_ADDR);
    esp_reg_writel(qts, base, A_SPI_MEM_USER, 0xf0000000);
    esp_reg_writel(qts, base, A_SPI_MEM_USER1, 0x7c000003);
    esp_reg_writel(qts, base, A_SPI_MEM_USER2, 0x700000eb);
    esp_reg_writel(qts, base, A_SPI_MEM_MISO_DLEN, 63);
    esp_reg_writel(qts, base, A_SPI_MEM_W0, 0xa5a5a5a5);

    esp_qtest_system_reset(qts);

    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_CTRL), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_RD_STATUS), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_CACHE_FCTRL), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_ADDR), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_USER), ==,
                    R_SPI_MEM_USER_USR_COMMAND_MASK);
    /* 24 address bits and 8 dummy cycles */
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_USER1), ==, 0x5c000007);
    /* An 8-bit command */
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_USER2), ==, 0x70000000);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_MISO_DLEN), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, A_SPI_MEM_W0), ==, 0);

    g_assert_cmphex(spi_read(qts, base, &rom_dio), ==, flash_data(READ_ADDR));
    qtest_quit(qts);
}

static void register_riscv_spi_tests(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(read_cases); i++) {
        const ReadCase *c = &read_cases[i];

        for (size_t m = 0; m < ARRAY_SIZE(c->machines) && c->machines[m]; m++) {
            g_autofree char *path = NULL;
            ReadTest *t;

            if (!qtest_has_machine(c->machines[m])) {
                continue;
            }
            t = g_new(ReadTest, 1);
            t->c = c;
            t->machine = c->machines[m];
            path = g_strdup_printf("/esp/spi1/%s/%s", t->machine, c->name);
            qtest_add_data_func_full(path, t, test_read, g_free);
        }
    }

    if (qtest_has_machine("esp32c5")) {
        qtest_add_data_func("/esp/spi1/esp32c5/reset", "esp32c5", test_reset);
    }
}

ESP_QTEST_SUITE(register_riscv_spi_tests)
