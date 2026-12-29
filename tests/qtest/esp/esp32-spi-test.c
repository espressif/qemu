/*
 * QTest for flash reads through the ESP32 SPI1 controller.
 *
 * The register values are those the ESP32 ROM and ESP-IDF program. Both make
 * the dummy phase of a read longer to compensate for the input delay of the
 * GPIO matrix: by 2 cycles at 80 MHz, by 1 at 40 MHz, by none below.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "hw/sysbus.h"
#include "hw/misc/esp32_reg.h"
#include "hw/ssi/esp32_spi.h"
#include "esp-qtest.h"

#define READ_ADDR   0x40
#define READ_SIZE   (ESP32_SPI_BUF_WORDS * 4)

typedef struct {
    const char *name;
    uint8_t cmd;
    uint32_t ctrl;
    int addr_bits;      /* with the mode bits that are sent as address */
    int dummy_cycles;   /* without the compensation */
} FlashRead;

static const FlashRead flash_reads[] = {
    { "slow", 0x03, 0, 24, 0 },
    { "fast", 0x0b, 0, 24, 8 },
    { "dout", 0x3b, 0, 24, 8 },
    { "qout", 0x6b, 0, 24, 8 },
    { "dio-rom", 0xbb, R_SPI_CTRL_FREAD_DIO_MASK, 32, 0 },
    { "dio-idf", 0xbb, R_SPI_CTRL_FREAD_DIO_MASK, 28, 2 },
    { "qio-rom", 0xeb, R_SPI_CTRL_FREAD_QIO_MASK, 32, 4 },
    { "qio-idf", 0xeb, R_SPI_CTRL_FREAD_QIO_MASK, 28, 5 },
};

static void flash_read(QTestState *qts, const FlashRead *r, int extra_cycles,
                       uint32_t addr, uint32_t *data)
{
    const int cycles = r->dummy_cycles + extra_cycles;
    uint32_t user = R_SPI_USER_COMMAND_MASK | R_SPI_USER_ADDR_MASK |
                    R_SPI_USER_MISO_MASK;
    uint32_t user1 = 0;
    uint32_t user2 = 0;

    user1 = FIELD_DP32(user1, SPI_USER1, ADDR_BITLEN, r->addr_bits - 1);
    if (cycles) {
        user |= R_SPI_USER_DUMMY_MASK;
        user1 = FIELD_DP32(user1, SPI_USER1, DUMMY_CYCLELEN, cycles - 1);
    }
    user2 = FIELD_DP32(user2, SPI_USER2, COMMAND_BITLEN, 7);
    user2 = FIELD_DP32(user2, SPI_USER2, COMMAND_VALUE, r->cmd);

    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_CTRL, r->ctrl);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_USER, user);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_USER1, user1);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_USER2, user2);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_ADDR, addr << 8);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_MISO_DLEN, READ_SIZE * 8 - 1);
    esp_reg_writel(qts, DR_REG_SPI1_BASE, A_SPI_CMD, R_SPI_CMD_USR_MASK);

    for (int i = 0; i < ESP32_SPI_BUF_WORDS; i++) {
        data[i] = cpu_to_le32(esp_reg_readl(qts, DR_REG_SPI1_BASE,
                                            A_SPI_W0 + i * 4));
    }
}

/* The machine picks the flash part by the size of the image */
static void test_flash_read(const void *opaque)
{
    const int size_mb = GPOINTER_TO_INT(opaque);
    g_autofree char *path = NULL;
    uint8_t image[256];
    QTestState *qts;
    int fd;

    for (int i = 0; i < sizeof(image); i++) {
        image[i] = i;
    }
    fd = g_file_open_tmp("qtest.esp32-flash.XXXXXX", &path, NULL);
    g_assert_cmpint(fd, >=, 0);
    g_assert_cmpint(write(fd, image, sizeof(image)), ==, sizeof(image));
    g_assert_cmpint(ftruncate(fd, size_mb * MiB), ==, 0);
    close(fd);

    qts = qtest_initf("-machine esp32 -drive file=%s,if=mtd,format=raw", path);

    for (int i = 0; i < ARRAY_SIZE(flash_reads); i++) {
        for (int extra_cycles = 0; extra_cycles <= 2; extra_cycles++) {
            uint32_t data[ESP32_SPI_BUF_WORDS];

            g_test_message("%s read, %d extra cycles", flash_reads[i].name,
                           extra_cycles);
            flash_read(qts, &flash_reads[i], extra_cycles, READ_ADDR, data);
            g_assert_cmpmem(data, READ_SIZE, image + READ_ADDR, READ_SIZE);
        }
    }

    qtest_quit(qts);
    unlink(path);
}

static void register_esp32_spi_tests(void)
{
    if (qtest_has_machine("esp32")) {
        qtest_add_data_func("/esp/spi1/esp32/flash-read-4M",
                            GINT_TO_POINTER(4), test_flash_read);
        qtest_add_data_func("/esp/spi1/esp32/flash-read-8M",
                            GINT_TO_POINTER(8), test_flash_read);
        qtest_add_data_func("/esp/spi1/esp32/flash-read-16M",
                            GINT_TO_POINTER(16), test_flash_read);
    }
}

ESP_QTEST_SUITE(register_esp32_spi_tests)
