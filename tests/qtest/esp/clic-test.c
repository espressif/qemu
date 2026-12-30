/*
 * QTest for CLIC interrupt matrices across Espressif RISC-V CLIC SoCs.
 *
 * Covers rising and falling edge latching, clicintip write set/clear,
 * multi-source OR-gate and remap edge detection, level/edge switching,
 * system reset, cliccfg/clicintattr.mode clamping, and clicintctrl readback.
 * Hardware behaviour was verified on ESP32-C5 v1.0, ESP32-C61 v1.2,
 * ESP32-H4 v0.2, ESP32-P4 v3.1, and ESP32-S31 v0.0 silicon.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "esp-qtest.h"

#define CLIC_CONFIG_OFF         0x000
#define CLIC_INFO_OFF           0x004
#define CLIC_THRESH_OFF         0x008
#define CLIC_CTRL_OFF           0x1000

#define CLIC_INFO_EXPECTED      0x08600030u
#define CLIC_CTRL_RESET         0x1FC00000u

#define CLIC_ATTR_SHV           0x01u
#define CLIC_ATTR_TRIG_LEVEL0   0x00u
#define CLIC_ATTR_TRIG_EDGE_POS 0x02u
#define CLIC_ATTR_TRIG_LEVEL2   0x04u
#define CLIC_ATTR_TRIG_EDGE_NEG 0x06u

typedef struct {
    const char *machine;
    uint32_t map_base;
    uint32_t clic_base;
    const char *intmatrix_path;
    const char *out_irq_name;
    int src0;
    int src1;
    bool has_smode;
} ClicCase;

static uint32_t clic_ctrl_addr(const ClicCase *c, uint32_t line)
{
    return c->clic_base + CLIC_CTRL_OFF + line * 4;
}

static uint32_t clic_read_ctrl(QTestState *qts, const ClicCase *c,
                               uint32_t line)
{
    return qtest_readl(qts, clic_ctrl_addr(c, line));
}

static void clic_write_ctrl(QTestState *qts, const ClicCase *c,
                            uint32_t line, uint32_t val)
{
    qtest_writel(qts, clic_ctrl_addr(c, line), val);
}

static void clic_map_source(QTestState *qts, const ClicCase *c,
                            int src, uint32_t line)
{
    esp_reg_writel(qts, c->map_base, src * 4, line);
}

static void clic_set_source(QTestState *qts, const ClicCase *c,
                            int src, int level)
{
    qtest_set_irq_in(qts, c->intmatrix_path, NULL, src, level);
}

static void test_clic_readback(const void *data)
{
    const ClicCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 23;
    const uint32_t hi_line = 47;

    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_CONFIG_OFF), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_INFO_OFF),
                    ==, CLIC_INFO_EXPECTED);

    /* MMIO clicintthresh (+0x08) is RAZ/WI on standard CLIC silicon */
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_THRESH_OFF), ==, 0);
    esp_reg_writel(qts, c->clic_base, CLIC_THRESH_OFF, 0xFFFFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_THRESH_OFF), ==, 0);

    /* cliccfg clamping: [3:0]/[19:16]/[27:24] max 8, [5:4] max 1 (M+U) or 2 */
    const uint32_t cfg_all_ones = c->has_smode ? 0x08080028u : 0x08080018u;
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x00000000);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_CONFIG_OFF), ==, 0);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0xFFFFFFFF);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_CONFIG_OFF),
                    ==, cfg_all_ones);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x00000040);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_CONFIG_OFF), ==, 0);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x09090039);
    g_assert_cmphex(esp_reg_readl(qts, c->clic_base, CLIC_CONFIG_OFF),
                    ==, cfg_all_ones);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x00000000);

    /* Line 0 is RAZ/WI; external lines reset to ctl=0x1F, attr.mode=3 (0xC0) */
    g_assert_cmphex(clic_read_ctrl(qts, c, 0), ==, 0);
    clic_write_ctrl(qts, c, 0, 0xFFFFFFFF);
    g_assert_cmphex(clic_read_ctrl(qts, c, 0), ==, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, CLIC_CTRL_RESET);
    g_assert_cmphex(clic_read_ctrl(qts, c, hi_line), ==, CLIC_CTRL_RESET);

    /* Word write readback masking matches C5/P4 silicon */
    clic_write_ctrl(qts, c, line, 0x00000000);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0x1FC00000);

    clic_write_ctrl(qts, c, line, 0xFF000000);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0xFFC00000);

    clic_write_ctrl(qts, c, line, 0x20000000);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0x3FC00000);

    clic_write_ctrl(qts, c, line, 0x00FF0000);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0x1FC70000);

    clic_write_ctrl(qts, c, line, 0x0000FF00);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0x1FC00100);

    /* Byte writes update only the addressed byte */
    uint32_t base = clic_ctrl_addr(c, line);
    clic_write_ctrl(qts, c, line, 0x00000000);
    qtest_writeb(qts, base + 3, 0x40);
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_EDGE_POS | CLIC_ATTR_SHV);
    qtest_writeb(qts, base + 1, 0x01);
    qtest_writeb(qts, base + 0, 0x01);
    g_assert_cmphex(qtest_readb(qts, base + 0), ==, 0x01);
    g_assert_cmphex(qtest_readb(qts, base + 1), ==, 0x01);
    g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0xC3);
    g_assert_cmphex(qtest_readb(qts, base + 3), ==, 0x5F);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, 0x5FC30101);

    /* clicintattr.mode clamping vs cliccfg.nmbits */
    static const uint8_t modes[4] = { 0x00, 0x40, 0x80, 0xC0 };
    const uint8_t nm1_lo = c->has_smode ? 0x40 : 0x00;

    /* nmbits=0: all writes read back as M-mode (0xC0) and keep stored mode */
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x03);
    for (int i = 0; i < 4; i++) {
        qtest_writeb(qts, base + 2, modes[i]);
        g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0xC0);
    }

    /* Raising nmbits=1 after writing 0x00 under nmbits=0 preserves M-mode */
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x13);
    g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0xC0);

    /* nmbits=1: bit 7 selects M (0xC0) vs S (0x40 on S31) or U (0x00 on M+U) */
    for (int i = 0; i < 4; i++) {
        qtest_writeb(qts, base + 2, modes[i]);
        g_assert_cmphex(qtest_readb(qts, base + 2), ==,
                        (i < 2) ? nm1_lo : 0xC0);
    }

    /* Dynamic nmbits downgrade/upgrade preserves stored mode bits */
    qtest_writeb(qts, base + 2, 0x40);
    g_assert_cmphex(qtest_readb(qts, base + 2), ==, nm1_lo);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x03);
    g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0xC0);
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x13);
    g_assert_cmphex(qtest_readb(qts, base + 2), ==, nm1_lo);

    if (c->has_smode) {
        /* nmbits=2 (M+S+U): all 4 mode encodings round-trip */
        esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x23);
        for (int i = 0; i < 4; i++) {
            qtest_writeb(qts, base + 2, modes[i]);
            g_assert_cmphex(qtest_readb(qts, base + 2), ==, modes[i]);
        }
        qtest_writeb(qts, base + 2, 0x00);
        esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x13);
        g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0x40);
        esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x23);
        g_assert_cmphex(qtest_readb(qts, base + 2), ==, 0x00);
    }
    esp_reg_writel(qts, c->clic_base, CLIC_CONFIG_OFF, 0x00);

    /* Lines above 31 (e.g. line 47) use 64-bit bitmaps without truncation */
    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);
    clic_write_ctrl(qts, c, hi_line, (0x20u << 24) |
                    (CLIC_ATTR_TRIG_EDGE_POS << 16) | BIT(8));
    qtest_writeb(qts, clic_ctrl_addr(c, hi_line), 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, hi_line), ==, 0x3FC20101);
    g_assert_true(qtest_get_irq(qts, hi_line));
    qtest_writeb(qts, clic_ctrl_addr(c, hi_line), 0);
    g_assert_false(qtest_get_irq(qts, hi_line));

    qtest_quit(qts);
}

static void test_clic_rising_edge(const void *data)
{
    const ClicCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 23;
    const uint32_t line2 = 40;
    const uint32_t edge_cfg = (0x20u << 24) |
                              (CLIC_ATTR_TRIG_EDGE_POS << 16) | BIT(8);

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);

    clic_map_source(qts, c, c->src0, line);
    clic_map_source(qts, c, c->src1, line);
    clic_write_ctrl(qts, c, line, edge_cfg);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Rising edge latches pending even after source drops */
    clic_set_source(qts, c, c->src0, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    clic_set_source(qts, c, c->src0, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));

    /* Writing ip=0 clears pending and deasserts the CPU line */
    qtest_writeb(qts, clic_ctrl_addr(c, line), 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* 32-bit RMW clear (as IDF rv_utils_intr_edge_ack uses) works while high */
    clic_set_source(qts, c, c->src0, 1);
    g_assert_true(qtest_get_irq(qts, line));
    clic_write_ctrl(qts, c, line, clic_read_ctrl(qts, c, line) & ~1u);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Second source raising while OR output is already high does not edge */
    clic_set_source(qts, c, c->src1, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Dropping both sources and raising src1 produces a new rising edge */
    clic_set_source(qts, c, c->src0, 0);
    clic_set_source(qts, c, c->src1, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    clic_set_source(qts, c, c->src1, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    clic_set_source(qts, c, c->src1, 0);

    /* Software ip=1 / ip=0 writes work on an idle edge line */
    qtest_writeb(qts, clic_ctrl_addr(c, line), 0);
    g_assert_false(qtest_get_irq(qts, line));
    qtest_writeb(qts, clic_ctrl_addr(c, line), 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));

    /* Routing an already-high source onto an edge line latches a rising edge */
    clic_write_ctrl(qts, c, line2, edge_cfg);
    clic_map_source(qts, c, c->src0, 0);
    clic_set_source(qts, c, c->src0, 1);
    g_assert_false(qtest_get_irq(qts, line2));
    clic_map_source(qts, c, c->src0, line2);
    g_assert_cmphex(clic_read_ctrl(qts, c, line2) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line2));

    /* System reset clears latched pending state and restores defaults */
    esp_qtest_system_reset(qts);
    g_assert_cmphex(clic_read_ctrl(qts, c, line), ==, CLIC_CTRL_RESET);
    g_assert_cmphex(clic_read_ctrl(qts, c, line2), ==, CLIC_CTRL_RESET);
    g_assert_false(qtest_get_irq(qts, line));
    g_assert_false(qtest_get_irq(qts, line2));

    qtest_quit(qts);
}

static void test_clic_falling_edge(const void *data)
{
    const ClicCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 24;
    const uint32_t fall_cfg = (0x20u << 24) |
                              (CLIC_ATTR_TRIG_EDGE_NEG << 16) | BIT(8);

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);

    clic_map_source(qts, c, c->src0, line);
    clic_set_source(qts, c, c->src0, 1);
    /* Configure falling edge, then clear pending inherited from level=1 */
    clic_write_ctrl(qts, c, line, fall_cfg);
    qtest_writeb(qts, clic_ctrl_addr(c, line), 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Falling edge (1 -> 0) latches pending and survives return to 1 */
    clic_set_source(qts, c, c->src0, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    clic_set_source(qts, c, c->src0, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));

    /* Clear while low; rising edge (0 -> 1) does not trigger */
    clic_set_source(qts, c, c->src0, 0);
    qtest_writeb(qts, clic_ctrl_addr(c, line), 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    clic_set_source(qts, c, c->src0, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Unrouting an active source produces a 1 -> 0 falling edge on old line */
    clic_map_source(qts, c, c->src0, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));

    qtest_quit(qts);
}

static void test_clic_level_and_switch(const void *data)
{
    const ClicCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 25;
    const uint32_t base = clic_ctrl_addr(c, line);

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);
    clic_map_source(qts, c, c->src0, line);

    /* Level trig=0b00: ip tracks source, software ip writes are ignored */
    clic_write_ctrl(qts, c, line, (0x20u << 24) |
                    (CLIC_ATTR_TRIG_LEVEL0 << 16) | BIT(8));
    qtest_writeb(qts, base, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    clic_set_source(qts, c, c->src0, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    qtest_writeb(qts, base, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));

    /* Level trig=0b10 is also active-high level (matches C5/P4 silicon) */
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_LEVEL2);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    clic_set_source(qts, c, c->src0, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Level -> edge preserves pending=1 when source is high */
    clic_set_source(qts, c, c->src0, 1);
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_LEVEL0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_EDGE_POS);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    g_assert_true(qtest_get_irq(qts, line));
    /* Word write switching level -> edge with ip=0 keeps inherited ip=1 */
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_LEVEL0);
    clic_write_ctrl(qts, c, line, (0x20u << 24) |
                    (CLIC_ATTR_TRIG_EDGE_POS << 16) | BIT(8));
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    /* Once in edge mode, ip=0 clears it */
    qtest_writeb(qts, base, 0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Edge -> level (with source=0) clears latched pending before return */
    clic_set_source(qts, c, c->src0, 0);
    qtest_writeb(qts, base, 1);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 1);
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_LEVEL0);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    qtest_writeb(qts, base + 2, CLIC_ATTR_TRIG_EDGE_POS);
    g_assert_cmphex(clic_read_ctrl(qts, c, line) & 1, ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    qtest_quit(qts);
}

static void register_clic_tests(void)
{
    static const ClicCase cases[] = {
        {
            .machine = "esp32c5",
            .map_base = 0x60010000,
            .clic_base = 0x20800000,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32c5.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
        {
            .machine = "esp32c61",
            .map_base = 0x60010000,
            .clic_base = 0x20800000,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32c61.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
        {
            .machine = "esp32h4",
            .map_base = 0x6009A000,
            .clic_base = 0x20800000,
            .intmatrix_path = "/machine/intmatrix0",
            .out_irq_name = "misc.esp32h4.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
        {
            .machine = "esp32p4",
            .map_base = 0x500D6000,
            .clic_base = 0x20800000,
            .intmatrix_path = "/machine/intmatrix0",
            .out_irq_name = "misc.esp32p4.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
        {
            .machine = "esp32s31",
            .map_base = 0x20585000,
            .clic_base = 0x10800000,
            .intmatrix_path = "/machine/intmatrix0",
            .out_irq_name = "misc.esp32s31.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
            .has_smode = true,
        },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        if (!qtest_has_machine(cases[i].machine)) {
            continue;
        }
        g_autofree char *p_readback =
            g_strdup_printf("/esp/clic/%s/readback", cases[i].machine);
        g_autofree char *p_rising =
            g_strdup_printf("/esp/clic/%s/rising-edge", cases[i].machine);
        g_autofree char *p_falling =
            g_strdup_printf("/esp/clic/%s/falling-edge", cases[i].machine);
        g_autofree char *p_level =
            g_strdup_printf("/esp/clic/%s/level-and-switch", cases[i].machine);

        qtest_add_data_func(p_readback, &cases[i], test_clic_readback);
        qtest_add_data_func(p_rising, &cases[i], test_clic_rising_edge);
        qtest_add_data_func(p_falling, &cases[i], test_clic_falling_edge);
        qtest_add_data_func(p_level, &cases[i], test_clic_level_and_switch);
    }
}

ESP_QTEST_SUITE(register_clic_tests)
