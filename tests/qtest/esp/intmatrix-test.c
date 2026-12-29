/*
 * QTest for ESP interrupt matrix INTR_STATUS registers, Region 0 layouts,
 * and legacy INTC / PLIC CPU line priority registers.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/bitops.h"
#include "esp-qtest.h"

#define MAX_STATUS_WORDS 4

typedef struct {
    const char *machine;
    const char *core0_path;
    const char *core1_path; /* NULL if single-core or shared with core0_path */
    uint32_t core0_status;
    uint32_t core1_status;  /* 0 if single-core */
    int status_words;
    int word_sources[MAX_STATUS_WORDS]; /* -1 if unused */
    int reset_source;
} IntMatrixCase;

static uint32_t read_status(QTestState *qts, uint32_t base, int word)
{
    return esp_reg_readl(qts, base, 4 * word);
}

static void set_source(QTestState *qts, const char *path, int source, int level)
{
    qtest_set_irq_in(qts, path, NULL, source, level);
}

static void test_status(const void *data)
{
    const IntMatrixCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);

    /* No source is asserted after reset */
    for (int word = 0; word < c->status_words; ++word) {
        g_assert_cmphex(read_status(qts, c->core0_status, word), ==, 0);
        if (c->core1_status) {
            g_assert_cmphex(read_status(qts, c->core1_status, word), ==, 0);
        }
    }

    /* Writing a non-zero value to an idle status word must have no effect */
    qtest_writel(qts, c->core0_status, 0x15);
    g_assert_cmphex(read_status(qts, c->core0_status, 0), ==, 0);

    /* Raw source levels appear in each status word regardless of mapping */
    for (int word = 0; word < c->status_words; ++word) {
        int src = c->word_sources[word];
        if (src < 0) {
            continue;
        }
        set_source(qts, c->core0_path, src, 1);
        if (c->core1_path) {
            set_source(qts, c->core1_path, src, 1);
        }
    }

    for (int word = 0; word < c->status_words; ++word) {
        int src = c->word_sources[word];
        if (src < 0) {
            continue;
        }
        uint32_t expected = BIT(src - 32 * word);
        g_assert_cmphex(read_status(qts, c->core0_status, word), ==, expected);
        if (c->core1_status) {
            g_assert_cmphex(read_status(qts, c->core1_status, word), ==,
                            expected);
        }
    }

    /* Status registers are read-only, and lowering a source clears its bit */
    int src0 = c->word_sources[0];
    qtest_writel(qts, c->core0_status, 0);
    g_assert_cmphex(read_status(qts, c->core0_status, 0), ==, BIT(src0));
    set_source(qts, c->core0_path, src0, 0);
    g_assert_cmphex(read_status(qts, c->core0_status, 0), ==, 0);
    if (c->core1_status) {
        if (c->core1_path) {
            /* Separate per-core matrix keeps core1's input independent */
            g_assert_cmphex(read_status(qts, c->core1_status, 0), ==,
                            BIT(src0));
            set_source(qts, c->core1_path, src0, 0);
        }
        g_assert_cmphex(read_status(qts, c->core1_status, 0), ==, 0);
    }

    qtest_quit(qts);
}

static void test_system_reset(const void *data)
{
    const IntMatrixCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    int word = c->reset_source / 32;
    int bit = c->reset_source % 32;

    /* A system reset deasserts every source, also those without a reset */
    set_source(qts, c->core0_path, c->reset_source, 1);
    if (c->core1_path) {
        set_source(qts, c->core1_path, c->reset_source, 1);
    }
    g_assert_cmphex(read_status(qts, c->core0_status, word), ==, BIT(bit));
    esp_qtest_system_reset(qts);
    g_assert_cmphex(read_status(qts, c->core0_status, word), ==, 0);
    if (c->core1_status) {
        g_assert_cmphex(read_status(qts, c->core1_status, word), ==, 0);
    }

    qtest_quit(qts);
}

static void test_p4_high_sources(void)
{
    QTestState *qts = qtest_initf("-machine esp32p4");
    const uint32_t base = 0x500D6000;

    /* 0x200..0x20c (status 0..3) and 0x210 (clock gate) are not map entries */
    for (uint32_t off = 0x200; off <= 0x210; off += 4) {
        esp_reg_writel(qts, base, off, 0x15);
        g_assert_cmphex(esp_reg_readl(qts, base, off), ==, 0);
    }

    /* 0x214..0x21c are map registers for rev >= 3.0 sources 133..135 */
    for (uint32_t i = 0; i < 3; ++i) {
        uint32_t off = 0x214 + i * 4;
        esp_reg_writel(qts, base, off, 0x12 + i);
        g_assert_cmphex(esp_reg_readl(qts, base, off), ==, 0x12 + i);
    }

    /* INTR_STATUS_REG_4 at 0x220 reports raw levels of sources 133..135 */
    g_assert_cmphex(esp_reg_readl(qts, base, 0x220), ==, 0);
    set_source(qts, "/machine/intmatrix0", 133, 1);
    set_source(qts, "/machine/intmatrix0", 135, 1);
    g_assert_cmphex(esp_reg_readl(qts, base, 0x220), ==, BIT(0) | BIT(2));

    /* INTR_STATUS_REG_4 is read-only and clears on lower / system reset */
    esp_reg_writel(qts, base, 0x220, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, 0x220), ==, BIT(0) | BIT(2));
    set_source(qts, "/machine/intmatrix0", 133, 0);
    g_assert_cmphex(esp_reg_readl(qts, base, 0x220), ==, BIT(2));
    esp_qtest_system_reset(qts);
    g_assert_cmphex(esp_reg_readl(qts, base, 0x220), ==, 0);

    qtest_quit(qts);
}

typedef struct {
    const char *machine;
    uint32_t map_base;
    uint32_t plic_base;
    uint32_t first_dead_prio_off;
    uint32_t dead_prio_line;
} NoOverlayCase;

static void test_no_c3_overlay(const void *data)
{
    const NoOverlayCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);

    /* Configure PLIC via Region 1 */
    esp_reg_writel(qts, c->plic_base, 0x00, BIT(c->dead_prio_line));
    esp_reg_writel(qts, c->plic_base, 0x10 + c->dead_prio_line * 4, 3);
    esp_reg_writel(qts, c->plic_base, 0x90, 2);

    /* Removed C3 prio/threshold offsets in Region 0 must read 0 */
    g_assert_cmphex(esp_reg_readl(qts, c->map_base, c->first_dead_prio_off),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->map_base, 0x194), ==, 0);

    /* Writing those Region 0 offsets must not alter Region 0 or PLIC state */
    esp_reg_writel(qts, c->map_base, c->first_dead_prio_off, 5);
    esp_reg_writel(qts, c->map_base, 0x194, 7);
    g_assert_cmphex(esp_reg_readl(qts, c->map_base, c->first_dead_prio_off),
                    ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->map_base, 0x194), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->plic_base,
                                  0x10 + c->dead_prio_line * 4), ==, 3);
    g_assert_cmphex(esp_reg_readl(qts, c->plic_base, 0x90), ==, 2);
    g_assert_cmphex(esp_reg_readl(qts, c->plic_base, 0x00), ==,
                    BIT(c->dead_prio_line));

    qtest_quit(qts);
}

typedef struct {
    const char *machine;
    uint32_t map_base;
    uint32_t ctrl_base;
    uint32_t enable_off;
    uint32_t type_off;
    uint32_t eip_off;
    uint32_t prio_off;
    uint32_t thresh_off;
    const char *intmatrix_path;
    const char *out_irq_name;
    int src0;
    int src1;
} IntcPrioCase;

static void test_intc_prio_line31(const void *data)
{
    const IntcPrioCase *c = data;
    QTestState *qts = qtest_initf("-machine %s", c->machine);
    const uint32_t low_line = 30;
    const uint32_t high_line = 31;
    const uint32_t both_mask = BIT(low_line) | BIT(high_line);

    qtest_irq_intercept_out_named(qts, c->intmatrix_path, c->out_irq_name);

    /* Reset defaults for priority registers 1..31 and threshold are 0 */
    for (uint32_t line = 1; line <= 31; line++) {
        g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base,
                                      c->prio_off + line * 4), ==, 0);
    }
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->thresh_off), ==, 0);

    /* All lines 1..31 accept 4-bit priorities without bleeding into THRESH */
    for (uint32_t line = 1; line <= 31; line++) {
        uint32_t prio = (line % 15) + 1;
        esp_reg_writel(qts, c->ctrl_base, c->prio_off + line * 4,
                       0xFFFFFFF0u | prio);
    }
    for (uint32_t line = 1; line <= 31; line++) {
        uint32_t expected = (line % 15) + 1;
        g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base,
                                      c->prio_off + line * 4), ==, expected);
    }
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->thresh_off), ==, 0);

    /* Line 31 masks writes to 4 bits and stays independent of THRESH */
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 0xFFFFFFFFu);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base,
                                  c->prio_off + high_line * 4), ==, 0xF);
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 0xFFFFFFFFu);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->thresh_off), ==, 0xF);
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 0x5A);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base,
                                  c->prio_off + high_line * 4), ==, 0xA);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->thresh_off), ==, 0xF);

    /* Threshold arbitration between line 30 (prio 4) and line 31 (prio 7) */
    esp_reg_writel(qts, c->map_base, c->src0 * 4, low_line);
    esp_reg_writel(qts, c->map_base, c->src1 * 4, high_line);
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + low_line * 4, 4);
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 7);
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 1);
    esp_reg_writel(qts, c->ctrl_base, c->type_off, 0);
    esp_reg_writel(qts, c->ctrl_base, c->enable_off, both_mask);

    set_source(qts, c->intmatrix_path, c->src0, 1);
    set_source(qts, c->intmatrix_path, c->src1, 1);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, both_mask);
    g_assert_true(qtest_get_irq(qts, low_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    /* Threshold 5 masks line 30 while line 31 remains asserted */
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 5);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, BIT(high_line));
    g_assert_false(qtest_get_irq(qts, low_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    /* Threshold equal to line 31 priority still asserts; above it masks */
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 7);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, BIT(high_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 8);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, 0);
    g_assert_false(qtest_get_irq(qts, high_line));

    /* Updating line 31 priority re-evaluates output immediately */
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 10);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, BIT(high_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 7);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, 0);
    g_assert_false(qtest_get_irq(qts, high_line));

    /* Max 4-bit priority (15) asserts against max threshold (15) */
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 15);
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 15);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) & both_mask,
                    ==, BIT(high_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    /* Edge-triggered line 31 latches under threshold, asserts on prio raise */
    set_source(qts, c->intmatrix_path, c->src0, 0);
    set_source(qts, c->intmatrix_path, c->src1, 0);
    esp_reg_writel(qts, c->ctrl_base, c->type_off, BIT(high_line));
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 3);
    esp_reg_writel(qts, c->ctrl_base, c->thresh_off, 5);
    set_source(qts, c->intmatrix_path, c->src1, 1);
    set_source(qts, c->intmatrix_path, c->src1, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) &
                    BIT(high_line), ==, 0);
    g_assert_false(qtest_get_irq(qts, high_line));
    esp_reg_writel(qts, c->ctrl_base, c->prio_off + high_line * 4, 5);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off) &
                    BIT(high_line), ==, BIT(high_line));
    g_assert_true(qtest_get_irq(qts, high_line));

    /* System reset restores line 31 priority and lowers its output */
    esp_qtest_system_reset(qts);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base,
                                  c->prio_off + high_line * 4), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->thresh_off), ==, 0);
    g_assert_cmphex(esp_reg_readl(qts, c->ctrl_base, c->eip_off), ==, 0);
    g_assert_false(qtest_get_irq(qts, high_line));

    qtest_quit(qts);
}

static void register_intmatrix_tests(void)
{
    static const IntMatrixCase cases[] = {
        {
            .machine = "esp32",
            .core0_path = "/machine/soc/intmatrix",
            .core0_status = 0x3FF000EC,
            .core1_status = 0x3FF000F8,
            .status_words = 3,
            .word_sources = { 20, 34, 68, -1 },
            .reset_source = 20,
        },
        {
            .machine = "esp32s3",
            .core0_path = "/machine/soc/intmatrix",
            .core0_status = 0x600C218C,
            .core1_status = 0x600C298C,
            .status_words = 4,
            .word_sources = { 27, 55, 81, -1 },
            .reset_source = 55,
        },
        {
            .machine = "esp32c3",
            .core0_path = "/machine/intmatrix",
            .core0_status = 0x600C20F8,
            .status_words = 2,
            .word_sources = { 21, 37, -1, -1 },
            .reset_source = 21,
        },
        {
            .machine = "esp32c6",
            .core0_path = "/machine/intmatrix",
            .core0_status = 0x60010134,
            .status_words = 3,
            .word_sources = { 25, 43, 70, -1 },
            .reset_source = 25,
        },
        {
            .machine = "esp32h2",
            .core0_path = "/machine/intmatrix",
            .core0_status = 0x60010104,
            .status_words = 3,
            .word_sources = { 10, 33, 64, -1 },
            .reset_source = 10,
        },
        {
            .machine = "esp32c5",
            .core0_path = "/machine/intmatrix",
            .core0_status = 0x60010150,
            .status_words = 3,
            .word_sources = { 10, 40, 80, -1 },
            .reset_source = 10,
        },
        {
            .machine = "esp32c61",
            .core0_path = "/machine/intmatrix",
            .core0_status = 0x60010108,
            .status_words = 3,
            .word_sources = { 10, 40, 65, -1 },
            .reset_source = 10,
        },
        {
            .machine = "esp32h4",
            .core0_path = "/machine/intmatrix0",
            .core1_path = "/machine/intmatrix1",
            .core0_status = 0x6009A188,
            .core1_status = 0x6009B188,
            .status_words = 4,
            .word_sources = { 26, 55, 68, 97 },
            .reset_source = 26,
        },
        {
            .machine = "esp32p4",
            .core0_path = "/machine/intmatrix0",
            .core1_path = "/machine/intmatrix1",
            .core0_status = 0x500D6200,
            .core1_status = 0x500D6A00,
            .status_words = 4,
            .word_sources = { 31, 46, 82, 127 },
            .reset_source = 82,
        },
    };

    static const NoOverlayCase overlay_cases[] = {
        {
            .machine = "esp32c6",
            .map_base = 0x60010000,
            .plic_base = 0x20001000,
            .first_dead_prio_off = 0x140,
            .dead_prio_line = 11,
        },
        {
            .machine = "esp32h2",
            .map_base = 0x60010000,
            .plic_base = 0x20001000,
            .first_dead_prio_off = 0x118,
            .dead_prio_line = 1,
        },
    };

    for (size_t i = 0; i < ARRAY_SIZE(cases); i++) {
        if (!qtest_has_machine(cases[i].machine)) {
            continue;
        }
        g_autofree char *status_path =
            g_strdup_printf("/esp/intmatrix/%s/status", cases[i].machine);
        g_autofree char *reset_path =
            g_strdup_printf("/esp/intmatrix/%s/system-reset", cases[i].machine);
        qtest_add_data_func(status_path, &cases[i], test_status);
        qtest_add_data_func(reset_path, &cases[i], test_system_reset);
    }

    if (qtest_has_machine("esp32p4")) {
        qtest_add_func("/esp/intmatrix/esp32p4/high-sources",
                       test_p4_high_sources);
    }

    static const IntcPrioCase prio_cases[] = {
        {
            .machine = "esp32c3",
            .map_base = 0x600C2000,
            .ctrl_base = 0x600C2000,
            .enable_off = 0x104,
            .type_off = 0x108,
            .eip_off = 0x110,
            .prio_off = 0x114,
            .thresh_off = 0x194,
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
            .eip_off = 0x0C,
            .prio_off = 0x10,
            .thresh_off = 0x90,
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
            .eip_off = 0x0C,
            .prio_off = 0x10,
            .thresh_off = 0x90,
            .intmatrix_path = "/machine/intmatrix",
            .out_irq_name = "misc.esp32h2.intmatrix.out_irqs",
            .src0 = 10,
            .src1 = 11,
        },
    };

    for (size_t i = 0; i < ARRAY_SIZE(overlay_cases); i++) {
        if (!qtest_has_machine(overlay_cases[i].machine)) {
            continue;
        }
        g_autofree char *path =
            g_strdup_printf("/esp/intmatrix/%s/no-c3-overlay",
                            overlay_cases[i].machine);
        qtest_add_data_func(path, &overlay_cases[i], test_no_c3_overlay);
    }

    for (size_t i = 0; i < ARRAY_SIZE(prio_cases); i++) {
        if (!qtest_has_machine(prio_cases[i].machine)) {
            continue;
        }
        g_autofree char *path =
            g_strdup_printf("/esp/intmatrix/%s/prio-line31",
                            prio_cases[i].machine);
        qtest_add_data_func(path, &prio_cases[i], test_intc_prio_line31);
    }
}

ESP_QTEST_SUITE(register_intmatrix_tests)
