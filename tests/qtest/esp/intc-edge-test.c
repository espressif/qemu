/*
 * QTest for edge-triggered interrupt lines on legacy INTC / PLIC SoCs
 * (ESP32-C3, ESP32-C6, ESP32-H2).
 *
 * Covers register readback and bit 0 masking, rising-edge latching,
 * multi-source OR-gate and remap edge detection, enable/threshold gating,
 * unclaimed CLEAR_REG vs TRM disable+clear flush semantics, level/edge mode
 * switching, and system reset.
 * Hardware behaviour was verified on ESP32-C3 v0.3, ESP32-C6 v0.0, and
 * ESP32-H2 v0.0 silicon.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "esp-qtest.h"

typedef struct {
    const char *machine;
    uint32_t map_base;
    uint32_t ctrl_base;
    uint32_t enable_off;
    uint32_t type_off;
    uint32_t clear_off;
    uint32_t eip_off;
    uint32_t prio_off;
    uint32_t thresh_off;
    bool bit0_writable;
    const char *intmatrix_path;
    const char *out_irq_name;
    int src0;
    int src1;
} IntcEdgeCase;

static void map_source(QTestState *qts, const IntcEdgeCase *c,
                       int src, uint32_t line)
{
    esp_reg_writel(qts, c->map_base, src * 4, line);
}

static void set_source(QTestState *qts, const IntcEdgeCase *c,
                       int src, int level)
{
    qtest_set_irq_in(qts, c->intmatrix_path, NULL, src, level);
}

static uint32_t read_en(QTestState *qts, const IntcEdgeCase *c)
{
    return esp_reg_readl(qts, c->ctrl_base, c->enable_off);
}

static void write_en(QTestState *qts, const IntcEdgeCase *c, uint32_t v)
{
    esp_reg_writel(qts, c->ctrl_base, c->enable_off, v);
}

static uint32_t read_type(QTestState *qts, const IntcEdgeCase *c)
{
    return esp_reg_readl(qts, c->ctrl_base, c->type_off);
}

static void write_type(QTestState *qts, const IntcEdgeCase *c, uint32_t v)
{
    esp_reg_writel(qts, c->ctrl_base, c->type_off, v);
}

static uint32_t read_clear(QTestState *qts, const IntcEdgeCase *c)
{
    return esp_reg_readl(qts, c->ctrl_base, c->clear_off);
}

static void write_clear(QTestState *qts, const IntcEdgeCase *c, uint32_t v)
{
    esp_reg_writel(qts, c->ctrl_base, c->clear_off, v);
}

static uint32_t read_eip(QTestState *qts, const IntcEdgeCase *c)
{
    return esp_reg_readl(qts, c->ctrl_base, c->eip_off);
}

static void set_prio(QTestState *qts, const IntcEdgeCase *c,
                     uint32_t line, uint32_t prio)
{
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + line * 4, prio);
}

static void set_thresh(QTestState *qts, const IntcEdgeCase *c, uint32_t thr)
{
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, thr);
}

/* Flush an unclaimed edge interrupt per TRM: disable, toggle clear, re-enable */
static void flush_unclaimed(QTestState *qts, const IntcEdgeCase *c,
                            uint32_t line)
{
    uint32_t en = read_en(qts, c);
    write_en(qts, c, en & ~BIT(line));
    write_clear(qts, c, BIT(line));
    write_clear(qts, c, 0);
    write_en(qts, c, en);
}

static void test_intc_readback(const void *data)
{
    const IntcEdgeCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t expected_mask = c->bit0_writable ? 0xFFFFFFFFu : 0xFFFFFFFEu;

    /* Reset defaults are 0 */
    g_assert_cmphex(read_en(qts, c), ==, 0);
    g_assert_cmphex(read_type(qts, c), ==, 0);
    g_assert_cmphex(read_clear(qts, c), ==, 0);
    g_assert_cmphex(read_eip(qts, c), ==, 0);

    /* ENABLE, TYPE, and CLEAR read back written bits (bit 0 masked on PLIC) */
    write_en(qts, c, 0xFFFFFFFFu);
    g_assert_cmphex(read_en(qts, c), ==, expected_mask);
    write_type(qts, c, 0xFFFFFFFFu);
    g_assert_cmphex(read_type(qts, c), ==, expected_mask);
    write_clear(qts, c, 0xFFFFFFFFu);
    g_assert_cmphex(read_clear(qts, c), ==, expected_mask);

    /* EIP_STATUS is read-only */
    esp_reg_writel(qts, c->ctrl_base, c->eip_off, 0xFFFFFFFFu);
    g_assert_cmphex(read_eip(qts, c), ==, 0);

    /* System reset restores all registers to 0 */
    esp_qtest_system_reset(qts);
    g_assert_cmphex(read_en(qts, c), ==, 0);
    g_assert_cmphex(read_type(qts, c), ==, 0);
    g_assert_cmphex(read_clear(qts, c), ==, 0);
    g_assert_cmphex(read_eip(qts, c), ==, 0);

    qtest_quit(qts);
}

static void test_intc_rising_edge(const void *data)
{
    const IntcEdgeCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 7;
    const uint32_t line2 = 12;

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);

    map_source(qts, c, c->src0, line);
    map_source(qts, c, c->src1, line);
    set_prio(qts, c, line, 1);
    set_thresh(qts, c, 1);
    write_type(qts, c, BIT(line));
    write_en(qts, c, BIT(line));

    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Rising edge latches pending and survives source drop */
    set_source(qts, c, c->src0, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));

    /* Toggling CLEAR on an unclaimed enabled edge line does not clear it */
    write_clear(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    write_clear(qts, c, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));

    /* Disabling ENABLE alone masks EIP/IRQ but preserves the latched edge */
    write_en(qts, c, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    write_en(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));

    /* TRM unclaimed flush (EN=0, CLEAR=1->0, EN=1) clears pending */
    flush_unclaimed(qts, c, line);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Falling edge (1 -> 0) does not latch */
    set_source(qts, c, c->src0, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    flush_unclaimed(qts, c, line);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Multi-source OR-gate: second source rising while OR is high does not edge */
    set_source(qts, c, c->src0, 1);
    flush_unclaimed(qts, c, line);
    set_source(qts, c, c->src1, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    set_source(qts, c, c->src1, 0);
    set_source(qts, c, c->src1, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    set_source(qts, c, c->src1, 0);
    flush_unclaimed(qts, c, line);

    /* Rising edge while ENABLE=0 does not latch, nor does EN 0->1 while high */
    write_en(qts, c, 0);
    set_source(qts, c, c->src0, 1);
    set_source(qts, c, c->src0, 0);
    write_en(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    write_en(qts, c, 0);
    set_source(qts, c, c->src0, 1);
    write_en(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);

    /* Rising edge while masked by threshold latches and appears once unmasked */
    set_thresh(qts, c, 2);
    set_source(qts, c, c->src0, 1);
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    set_thresh(qts, c, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    flush_unclaimed(qts, c, line);

    /* Routing an already-high source onto an enabled edge line latches */
    set_prio(qts, c, line2, 1);
    write_type(qts, c, BIT(line) | BIT(line2));
    write_en(qts, c, BIT(line) | BIT(line2));
    map_source(qts, c, c->src0, 0);
    set_source(qts, c, c->src0, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line2), ==, 0);
    map_source(qts, c, c->src0, line2);
    g_assert_cmphex(read_eip(qts, c) & BIT(line2), ==, BIT(line2));
    g_assert_true(qtest_get_irq(qts, line2));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line2), ==, BIT(line2));
    g_assert_true(qtest_get_irq(qts, line2));

    /* System reset clears latched edge state and lowers output IRQs */
    esp_qtest_system_reset(qts);
    g_assert_cmphex(read_eip(qts, c), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    g_assert_false(qtest_get_irq(qts, line2));

    qtest_quit(qts);
}

static void test_intc_level_and_switch(const void *data)
{
    const IntcEdgeCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t line = 9;

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);

    map_source(qts, c, c->src0, line);
    set_prio(qts, c, line, 1);
    set_thresh(qts, c, 1);
    write_type(qts, c, 0);
    write_en(qts, c, BIT(line));

    /* CLEAR_REG has no effect on level-triggered lines */
    set_source(qts, c, c->src0, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    write_clear(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    write_clear(qts, c, 0);

    /* Pulse in level mode does not latch in the background */
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    write_type(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Level -> edge while source is high (and enabled) latches pending */
    write_type(qts, c, 0);
    set_source(qts, c, c->src0, 1);
    write_type(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));

    /* Edge (latched=1, src=0) -> level clears pending; returning stays 0 */
    write_type(qts, c, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));
    write_type(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* Edge (latched=0, src=1) -> level -> edge latches pending */
    set_source(qts, c, c->src0, 1);
    flush_unclaimed(qts, c, line);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    write_type(qts, c, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    write_type(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    flush_unclaimed(qts, c, line);

    /* Level -> edge while ENABLE=0 and source=1 does not latch */
    write_type(qts, c, 0);
    write_en(qts, c, 0);
    set_source(qts, c, c->src0, 1);
    write_type(qts, c, BIT(line));
    set_source(qts, c, c->src0, 0);
    write_en(qts, c, BIT(line));
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, 0);
    g_assert_false(qtest_get_irq(qts, line));

    /* PRI=0 with THRESH=0 asserts EIP and IRQ for both level and edge */
    set_prio(qts, c, line, 0);
    set_thresh(qts, c, 0);
    write_type(qts, c, 0);
    set_source(qts, c, c->src0, 1);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));
    set_source(qts, c, c->src0, 0);
    write_type(qts, c, BIT(line));
    set_source(qts, c, c->src0, 1);
    set_source(qts, c, c->src0, 0);
    g_assert_cmphex(read_eip(qts, c) & BIT(line), ==, BIT(line));
    g_assert_true(qtest_get_irq(qts, line));

    qtest_quit(qts);
}

static void register_intc_edge_tests(void)
{
    static const IntcEdgeCase cases[] = {
        {
            .machine = "esp32c3",
            .map_base = 0x600C2000,
            .ctrl_base = 0x600C2000,
            .enable_off = 0x104,
            .type_off = 0x108,
            .clear_off = 0x10C,
            .eip_off = 0x110,
            .prio_off = 0x114,
            .thresh_off = 0x194,
            .bit0_writable = true,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32c3.intmatrix.out_irqs",
            .src0 = 52,
            .src1 = 53,
        },
        {
            .machine = "esp32c6",
            .map_base = 0x60010000,
            .ctrl_base = 0x20001000,
            .enable_off = 0x00,
            .type_off = 0x04,
            .clear_off = 0x08,
            .eip_off = 0x0C,
            .prio_off = 0x10,
            .thresh_off = 0x90,
            .bit0_writable = false,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32c6.intmatrix.out_irqs",
            .src0 = 25,
            .src1 = 26,
        },
        {
            .machine = "esp32h2",
            .map_base = 0x60010000,
            .ctrl_base = 0x20001000,
            .enable_off = 0x00,
            .type_off = 0x04,
            .clear_off = 0x08,
            .eip_off = 0x0C,
            .prio_off = 0x10,
            .thresh_off = 0x90,
            .bit0_writable = false,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32h2.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        if (!qtest_has_machine(cases[i].machine)) {
            continue;
        }
        g_autofree char *p_readback =
            g_strdup_printf("/esp/intc-edge/%s/readback", cases[i].machine);
        g_autofree char *p_rising =
            g_strdup_printf("/esp/intc-edge/%s/rising-edge", cases[i].machine);
        g_autofree char *p_level =
            g_strdup_printf("/esp/intc-edge/%s/level-and-switch",
                            cases[i].machine);

        qtest_add_data_func(p_readback, &cases[i], test_intc_readback);
        qtest_add_data_func(p_rising, &cases[i], test_intc_rising_edge);
        qtest_add_data_func(p_level, &cases[i], test_intc_level_and_switch);
    }
}

ESP_QTEST_SUITE(register_intc_edge_tests)
