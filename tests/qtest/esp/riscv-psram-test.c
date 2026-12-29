/*
 * QTest for Quad PSRAM on ESP32-C5, ESP32-C61, and ESP32-H4:
 * SPI1 CS0/CS1 selection, Quad SPI commands (READ_ID, WRITE/READ,
 * QUAD_WRITE/FAST_READ_QUAD with QIO dummy cycles), address wrapping,
 * SPI0 MMU page mapping (including configurable page sizes and aliasing),
 * and GDMA transfers between internal RAM and mapped PSRAM.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "qemu/units.h"
#include "hw/dma/esp_gdma.h"
#include "hw/misc/esp32c5_spi_mem.h"
#include "hw/ssi/esp32c3_spi.h"
#include "esp-qtest.h"

#include <glib/gstdio.h>

#define PSRAM_CMD_READ             0x03
#define PSRAM_CMD_WRITE            0x02
#define PSRAM_CMD_QUAD_WRITE       0x38
#define PSRAM_CMD_FAST_READ_QUAD   0xEB
#define PSRAM_CMD_READ_ID          0x9F

#define SPI_MEM_MMU_ITEM_CONTENT   0x37C
#define SPI_MEM_MMU_ITEM_INDEX     0x380
#define SPI_MEM_MMU_POWER_CTRL     0x384

#define DCACHE_BASE                0x42000000

#define DESC_OWNER                 BIT(31)
#define DESC_EOF                   BIT(30)
#define DESC_CFG(len, eof) \
    (DESC_OWNER | ((eof) ? DESC_EOF : 0) | ((len) << 12) | (len))

typedef struct {
    const char *machine;
    uint32_t spi0_base;
    uint32_t spi1_base;
    uint32_t gdma_base;
    uint32_t dram_base;
    /* AHB GDMA channel-0 offsets */
    uint32_t in_int_raw;
    uint32_t in_int_clr;
    uint32_t out_int_clr;
    uint32_t in_conf0;
    uint32_t in_link;
    uint32_t in_link_addr;
    uint32_t out_link;
    uint32_t out_link_addr;
} RiscvPsramChip;

static const RiscvPsramChip chips[] = {
    {
        .machine = "esp32c5",
        .spi0_base = 0x60002000,
        .spi1_base = 0x60003000,
        .gdma_base = 0x60080000,
        .dram_base = 0x40800000,
        .in_int_raw = 0x000,
        .in_int_clr = 0x00C,
        .out_int_clr = 0x03C,
        .in_conf0 = 0x070,
        .in_link = 0x080,
        .in_link_addr = 0x3AC,
        .out_link = 0x0E0,
        .out_link_addr = 0x3B8,
    },
    {
        .machine = "esp32c61",
        .spi0_base = 0x60002000,
        .spi1_base = 0x60003000,
        .gdma_base = 0x60080000,
        .dram_base = 0x40800000,
        .in_int_raw = 0x000,
        .in_int_clr = 0x00C,
        .out_int_clr = 0x03C,
        .in_conf0 = 0x070,
        .in_link = 0x080,
        .in_link_addr = 0x3AC,
        .out_link = 0x0E0,
        .out_link_addr = 0x3B8,
    },
    {
        .machine = "esp32h4",
        .spi0_base = 0x60098000,
        .spi1_base = 0x60099000,
        .gdma_base = 0x6001F000,
        .dram_base = 0x40810000,
        .in_int_raw = 0x000,
        .in_int_clr = 0x00C,
        .out_int_clr = 0x05C,
        .in_conf0 = 0x100,
        .in_link = 0x110,
        .in_link_addr = 0x114,
        .out_link = 0x190,
        .out_link_addr = 0x194,
    },
};

static void select_cs0(QTestState *qts, uint32_t spi1)
{
    esp_reg_writel(qts, spi1, A_SPI_MEM_MISC, R_SPI_MEM_MISC_CS1_DIS_MASK);
}

static void select_cs1(QTestState *qts, uint32_t spi1)
{
    esp_reg_writel(qts, spi1, A_SPI_MEM_MISC, R_SPI_MEM_MISC_CS0_DIS_MASK);
}

static void spi1_cmd_setup(QTestState *qts, uint32_t spi1, uint32_t cmd,
                           uint32_t addr, uint32_t dummy_cycles,
                           uint32_t ctrl, uint32_t user_extra)
{
    uint32_t user = R_SPI_MEM_USER_USR_COMMAND_MASK |
                    R_SPI_MEM_USER_USR_ADDR_MASK | user_extra;
    uint32_t user1 = FIELD_DP32(0, SPI_MEM_USER1, USR_ADDR_BITLEN, 23);
    uint32_t user2 = 0;

    if (dummy_cycles > 0) {
        user |= R_SPI_MEM_USER_USR_DUMMY_MASK;
        user1 = FIELD_DP32(user1, SPI_MEM_USER1, USR_DUMMY_CYCLELEN,
                           dummy_cycles - 1);
    }
    user2 = FIELD_DP32(user2, SPI_MEM_USER2, USR_COMMAND_BITLEN, 7);
    user2 = FIELD_DP32(user2, SPI_MEM_USER2, USR_COMMAND_VALUE, cmd);

    esp_reg_writel(qts, spi1, A_SPI_MEM_CTRL, ctrl);
    esp_reg_writel(qts, spi1, A_SPI_MEM_USER, user);
    esp_reg_writel(qts, spi1, A_SPI_MEM_USER1, user1);
    esp_reg_writel(qts, spi1, A_SPI_MEM_USER2, user2);
    esp_reg_writel(qts, spi1, A_SPI_MEM_ADDR, addr);
}

static uint32_t psram_read_id(QTestState *qts, uint32_t spi1)
{
    spi1_cmd_setup(qts, spi1, PSRAM_CMD_READ_ID, 0, 0, 0,
                   R_SPI_MEM_USER_USR_MISO_MASK);
    esp_reg_writel(qts, spi1, A_SPI_MEM_MISO_DLEN, 23);
    esp_reg_writel(qts, spi1, A_SPI_MEM_W0, 0);
    esp_reg_writel(qts, spi1, A_SPI_MEM_CMD, R_SPI_MEM_CMD_USR_MASK);
    return esp_reg_readl(qts, spi1, A_SPI_MEM_W0) & 0xFFFFFF;
}

static void psram_spi_write32(QTestState *qts, uint32_t spi1, uint32_t cmd,
                              uint32_t addr, uint32_t val)
{
    spi1_cmd_setup(qts, spi1, cmd, addr, 0, 0, R_SPI_MEM_USER_USR_MOSI_MASK);
    esp_reg_writel(qts, spi1, A_SPI_MEM_MOSI_DLEN, 31);
    esp_reg_writel(qts, spi1, A_SPI_MEM_W0, val);
    esp_reg_writel(qts, spi1, A_SPI_MEM_CMD, R_SPI_MEM_CMD_USR_MASK);
}

static uint32_t psram_spi_read32(QTestState *qts, uint32_t spi1, uint32_t cmd,
                                 uint32_t addr, uint32_t dummy_cycles,
                                 uint32_t ctrl)
{
    spi1_cmd_setup(qts, spi1, cmd, addr, dummy_cycles, ctrl,
                   R_SPI_MEM_USER_USR_MISO_MASK);
    esp_reg_writel(qts, spi1, A_SPI_MEM_MISO_DLEN, 31);
    esp_reg_writel(qts, spi1, A_SPI_MEM_W0, 0);
    esp_reg_writel(qts, spi1, A_SPI_MEM_CMD, R_SPI_MEM_CMD_USR_MASK);
    return esp_reg_readl(qts, spi1, A_SPI_MEM_W0);
}

static void mmu_write_entry(QTestState *qts, uint32_t spi0, uint32_t idx,
                            uint32_t val)
{
    esp_reg_writel(qts, spi0, SPI_MEM_MMU_ITEM_INDEX, idx);
    esp_reg_writel(qts, spi0, SPI_MEM_MMU_ITEM_CONTENT, val);
}

static void test_not_selected_by_default(const void *data)
{
    const RiscvPsramChip *c = data;
    QTestState *qts = qtest_initf("-machine %s -m 4M", c->machine);

    /* Default SPI_MEM_MISC selects CS0 (flash), so CS1 PSRAM ignores writes. */
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_WRITE, 0x20, 0x12345678);

    select_cs1(qts, c->spi1_base);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x20, 0, 0), ==, 0);

    qtest_quit(qts);
}

static void test_spi1_quad_rw_and_wrap(const void *data)
{
    const RiscvPsramChip *c = data;
    const uint32_t psram_size = 4 * MiB;
    QTestState *qts = qtest_initf("-machine %s -m 4M", c->machine);

    select_cs1(qts, c->spi1_base);

    /* Verify Quad PSRAM ID: MFG=0xFF, KGD=0x5D, EID(4MB)=0x21 */
    g_assert_cmphex(psram_read_id(qts, c->spi1_base), ==, 0x215DFF);

    /* 1-bit SPI WRITE / READ */
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_WRITE, 0x100, 0x5A6B7C8D);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x100, 0, 0), ==, 0x5A6B7C8D);

    /* QPI QUAD_WRITE (0x38) and FAST_READ_QUAD (0xEB, 6 QIO dummy cycles) */
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_QUAD_WRITE, 0x200,
                      0xA5FF005A);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base,
                                     PSRAM_CMD_FAST_READ_QUAD, 0x200, 6,
                                     R_SPI_MEM_CTRL_FREAD_QIO_MASK),
                    ==, 0xA5FF005A);

    /* Address wraps at part size (4 MiB), including bursts crossing the end */
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x100 + psram_size, 0, 0), ==, 0x5A6B7C8D);
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_WRITE, psram_size - 2,
                      0xA1B2C3D4);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0, 0, 0) & 0xFFFF, ==, 0xA1B2);

    qtest_quit(qts);

    /* Verify 8 MiB size ID: EID(8MB)=0x40 */
    qts = qtest_initf("-machine %s -m 8M", c->machine);
    select_cs1(qts, c->spi1_base);
    g_assert_cmphex(psram_read_id(qts, c->spi1_base), ==, 0x405DFF);
    qtest_quit(qts);
}

static void test_mmu_mapping(const void *data)
{
    const RiscvPsramChip *c = data;
    QTestState *qts = qtest_initf("-machine %s -m 4M", c->machine);
    const uint32_t psram_flag = C5_MMU_VALID_BIT | C5_MMU_ACCESS_SPIRAM;

    select_cs1(qts, c->spi1_base);

    /* Map virtual page 0 -> physical PSRAM page 0; CPU write is visible on SPI1 */
    mmu_write_entry(qts, c->spi0_base, 0, psram_flag | 0);
    qtest_writel(qts, DCACHE_BASE + 0x40, 0xCAFEBABE);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x40), ==, 0xCAFEBABE);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x40, 0, 0), ==, 0xCAFEBABE);

    /* SPI1 write to physical page 1 is visible through mapped virtual page 1 */
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_WRITE, 0x10080, 0xDEADC0DE);
    mmu_write_entry(qts, c->spi0_base, 1, psram_flag | 1);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x10080), ==, 0xDEADC0DE);

    /* Aliasing: map virtual page 2 -> physical page 0 */
    mmu_write_entry(qts, c->spi0_base, 2, psram_flag | 0);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x20040), ==, 0xCAFEBABE);
    qtest_writel(qts, DCACHE_BASE + 0x20040, 0x13579BDF);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x40), ==, 0x13579BDF);

    /* Remap virtual page 2 -> physical page 1; physical page 0 stays intact */
    mmu_write_entry(qts, c->spi0_base, 2, psram_flag | 1);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x20080), ==, 0xDEADC0DE);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x40), ==, 0x13579BDF);

    /* Configurable page size: 16 KiB (code 2 in bits [4:3] of MMU_POWER_CTRL) */
    esp_reg_writel(qts, c->spi0_base, SPI_MEM_MMU_POWER_CTRL,
                   (2U << 3) | (1U << 2));
    psram_spi_write32(qts, c->spi1_base, PSRAM_CMD_WRITE, 0x4010, 0x87654321);
    mmu_write_entry(qts, c->spi0_base, 1, psram_flag | 1);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x4010), ==, 0x87654321);

    /* System reset restores CS1_DIS=1 and clears MMU entries */
    esp_qtest_system_reset(qts);
    g_assert_cmphex(esp_reg_readl(qts, c->spi1_base, A_SPI_MEM_MISC), ==,
                    R_SPI_MEM_MISC_CS1_DIS_MASK);
    esp_reg_writel(qts, c->spi0_base, SPI_MEM_MMU_ITEM_INDEX, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->spi0_base, SPI_MEM_MMU_ITEM_CONTENT),
                    ==, 0);

    qtest_quit(qts);
}

static void write_desc(QTestState *qts, uint32_t addr, uint32_t cfg,
                       uint32_t buf, uint32_t next)
{
    qtest_writel(qts, addr, cfg);
    qtest_writel(qts, addr + 4, buf);
    qtest_writel(qts, addr + 8, next);
}

static void run_m2m(QTestState *qts, const RiscvPsramChip *c,
                    uint32_t out_desc, uint32_t in_desc)
{
    esp_reg_writel(qts, c->gdma_base, c->in_int_clr, UINT32_MAX);
    esp_reg_writel(qts, c->gdma_base, c->out_int_clr, UINT32_MAX);
    esp_reg_writel(qts, c->gdma_base, c->in_conf0,
                   R_GDMA_IN_CONF0_MEM_TRANS_EN_MASK);
    esp_reg_writel(qts, c->gdma_base, c->out_link_addr, out_desc);
    esp_reg_writel(qts, c->gdma_base, c->in_link_addr, in_desc);
    esp_reg_writel(qts, c->gdma_base, c->out_link, BIT(1));
    esp_reg_writel(qts, c->gdma_base, c->in_link, BIT(2));
}

static void test_gdma_psram(const void *data)
{
    const RiscvPsramChip *c = data;
    QTestState *qts = qtest_initf("-machine %s -m 4M", c->machine);
    const uint32_t out = c->dram_base + 0x1000;
    const uint32_t in = c->dram_base + 0x1040;
    const uint32_t src = c->dram_base + 0x1100;
    const uint32_t dst = c->dram_base + 0x1200;

    mmu_write_entry(qts, c->spi0_base, 0,
                    C5_MMU_VALID_BIT | C5_MMU_ACCESS_SPIRAM | 0);

    /* Internal DRAM -> PSRAM */
    qtest_writel(qts, src, 0x11223344);
    write_desc(qts, out, DESC_CFG(4, true), src, 0);
    write_desc(qts, in, DESC_OWNER | 4, DCACHE_BASE, 0);
    run_m2m(qts, c, out, in);
    g_assert_cmphex(esp_reg_readl(qts, c->gdma_base, c->in_int_raw) &
                    R_GDMA_INTERRUPT_IN_SUC_EOF_MASK, ==,
                    R_GDMA_INTERRUPT_IN_SUC_EOF_MASK);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE), ==, 0x11223344);

    /* PSRAM -> internal DRAM */
    write_desc(qts, out, DESC_CFG(4, true), DCACHE_BASE, 0);
    write_desc(qts, in, DESC_OWNER | 4, dst, 0);
    run_m2m(qts, c, out, in);
    g_assert_cmphex(esp_reg_readl(qts, c->gdma_base, c->in_int_raw) &
                    R_GDMA_INTERRUPT_IN_SUC_EOF_MASK, ==,
                    R_GDMA_INTERRUPT_IN_SUC_EOF_MASK);
    g_assert_cmphex(qtest_readl(qts, dst), ==, 0x11223344);

    qtest_quit(qts);
}

/*
 * Verify simultaneous SPI flash (CS0) and PSRAM (CS1) operation:
 * both attach cleanly to SPI1 without CS conflict, MMU maps flash (RO) and
 * PSRAM (RW) pages side by side, and without -m no PSRAM responds on CS1.
 */
static void test_flash_and_psram_coexistence(const void *data)
{
    const RiscvPsramChip *c = data;
    const size_t flash_size = 4 * MiB;
    g_autofree uint32_t *image = g_malloc(flash_size);
    g_autofree char *path = NULL;
    g_autoptr(GError) err = NULL;
    QTestState *qts;
    int fd;

    for (size_t off = 0; off < flash_size; off += 4) {
        image[off / 4] = cpu_to_le32((uint32_t)(off ^ 0xA5000000U));
    }

    fd = g_file_open_tmp("esp-riscv-psram-flash-XXXXXX.bin", &path, &err);
    g_assert_no_error(err);
    g_assert_cmpint(qemu_write_full(fd, image, flash_size), ==, flash_size);
    close(fd);

    qts = qtest_initf("-machine %s -m 4M "
                      "-drive file=%s,if=mtd,format=raw,readonly=on",
                      c->machine, path);
    g_unlink(path);

    /* Map virtual page 0 -> flash page 0 (RO), virtual page 1 -> PSRAM page 0 (RW) */
    mmu_write_entry(qts, c->spi0_base, 0, C5_MMU_VALID_BIT | 0);
    mmu_write_entry(qts, c->spi0_base, 1,
                    C5_MMU_VALID_BIT | C5_MMU_ACCESS_SPIRAM | 0);

    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x100), ==,
                    0xA5000100U);
    /* Write to RO flash page must not alter flash data */
    qtest_writel(qts, DCACHE_BASE + 0x100, 0xDEADBEEF);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x100), ==,
                    0xA5000100U);

    /* Write to RW PSRAM page and read it back via SPI1 CS1 */
    qtest_writel(qts, DCACHE_BASE + 0x10040, 0x55AA1234U);
    g_assert_cmphex(qtest_readl(qts, DCACHE_BASE + 0x10040), ==, 0x55AA1234U);

    select_cs1(qts, c->spi1_base);
    g_assert_cmphex(psram_read_id(qts, c->spi1_base), ==, 0x215DFF);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x40, 0, 0), ==, 0x55AA1234U);

    /* Switching back to CS0 reads flash via SPI1 */
    select_cs0(qts, c->spi1_base);
    g_assert_cmphex(psram_spi_read32(qts, c->spi1_base, PSRAM_CMD_READ,
                                     0x100, 0, 0), ==, 0xA5000100U);

    qtest_quit(qts);

    /* Without -m, no PSRAM is attached on CS1 */
    qts = qtest_initf("-machine %s", c->machine);
    select_cs1(qts, c->spi1_base);
    g_assert_cmphex(psram_read_id(qts, c->spi1_base), ==, 0);
    qtest_quit(qts);
}

static void register_riscv_psram_tests(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(chips); i++) {
        const RiscvPsramChip *c = &chips[i];
        g_autofree char *p1 = NULL;
        g_autofree char *p2 = NULL;
        g_autofree char *p3 = NULL;
        g_autofree char *p4 = NULL;
        g_autofree char *p5 = NULL;

        if (!qtest_has_machine(c->machine)) {
            continue;
        }
        p1 = g_strdup_printf("/esp/psram/%s/not-selected-by-default",
                             c->machine);
        p2 = g_strdup_printf("/esp/psram/%s/spi1-quad-rw-and-wrap",
                             c->machine);
        p3 = g_strdup_printf("/esp/psram/%s/mmu-mapping", c->machine);
        p4 = g_strdup_printf("/esp/psram/%s/gdma-psram", c->machine);
        p5 = g_strdup_printf("/esp/psram/%s/flash-and-psram", c->machine);

        qtest_add_data_func(p1, c, test_not_selected_by_default);
        qtest_add_data_func(p2, c, test_spi1_quad_rw_and_wrap);
        qtest_add_data_func(p3, c, test_mmu_mapping);
        qtest_add_data_func(p4, c, test_gdma_psram);
        qtest_add_data_func(p5, c, test_flash_and_psram_coexistence);
    }
}

ESP_QTEST_SUITE(register_riscv_psram_tests)
