/*
idf-build-file:
  dependencies:
    - unity
*/
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc_caps.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#if defined(__riscv) && !SOC_INT_CLIC_SUPPORTED

#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "riscv/csr.h"
#include "soc/interrupt_reg.h"
#include "soc/soc.h"
#include "soc/system_intr.h"
#include "soc/system_reg.h"

#ifdef SOC_INT_PLIC_SUPPORTED
#include "soc/intpri_reg.h"
#include "soc/plic_reg.h"
#define INTC_EIP_REG  PLIC_EMIP_STATUS_REG
#define INTC_SRC2_REG INTPRI_CPU_INTR_FROM_CPU_2_REG
#define INTC_SRC3_REG INTPRI_CPU_INTR_FROM_CPU_3_REG
#else
#define INTC_EIP_REG  INTERRUPT_CORE0_CPU_INT_EIP_STATUS_REG
#define INTC_SRC2_REG SYSTEM_CPU_INTR_FROM_CPU_2_REG
#define INTC_SRC3_REG SYSTEM_CPU_INTR_FROM_CPU_3_REG
#endif

#define INTC_EN_REG   INTERRUPT_CORE0_CPU_INT_ENABLE_REG
#define INTC_TYPE_REG INTERRUPT_CORE0_CPU_INT_TYPE_REG
#define INTC_CLR_REG  INTERRUPT_CORE0_CPU_INT_CLEAR_REG
#define INTC_THR_REG  INTERRUPT_CURRENT_CORE_INT_THRESH_REG

/* Written by raw_vector_table ISR */
static volatile uint32_t s_captured_mcause __attribute__((used));
/* Written by raw_vector_table ISR */
static volatile uint32_t s_trap_count __attribute__((used));

/*
 * Minimal vectored trap table used while MIE is controlled explicitly so tests
 * observe the exact hardware mcause selected on trap entry without IDF's
 * nesting prologue raising the threshold and preempting a lower-priority line.
 */
__attribute__((naked, section(".iram1"), aligned(256)))
static void raw_vector_table(void)
{
    __asm__ volatile (
        ".option push\n"
        ".option norvc\n"
        ".rept 32\n"
        "j 1f\n"
        ".endr\n"
        ".option pop\n"
        "1:\n"
        "addi sp, sp, -16\n"
        "sw t0, 0(sp)\n"
        "sw t1, 4(sp)\n"
        "csrr t0, mcause\n"
        "la t1, s_captured_mcause\n"
        "sw t0, 0(t1)\n"
        "la t1, s_trap_count\n"
        "lw t0, 0(t1)\n"
        "addi t0, t0, 1\n"
        "sw t0, 0(t1)\n"
        /* Clear mstatus.MPIE (bit 7) so mret returns with MIE=0 */
        "li t0, 0x80\n"
        "csrc mstatus, t0\n"
        "lw t0, 0(sp)\n"
        "lw t1, 4(sp)\n"
        "addi sp, sp, 16\n"
        "mret\n"
    );
}

typedef struct {
    int lo;
    int hi;
    uint32_t mstat;
    uint32_t mtvec;
    uint32_t en;
    uint32_t type;
    uint32_t clr;
    uint32_t thr;
    uint32_t prio_lo;
    uint32_t prio_hi;
#ifdef SOC_INT_PLIC_SUPPORTED
    uint32_t mie;
#endif
} SavedIntcState;

static void find_free_lines(int *lo_out, int *hi_out)
{
    uint32_t en = REG_READ(INTC_EN_REG);
    int lo = 0;
    int hi = 0;

    for (int i = 1; i <= 31; i++) {
#ifdef SOC_INT_PLIC_SUPPORTED
        /* Lines 3, 4, and 7 are reserved for CLINT on C6/H2 PLIC */
        if (i == 3 || i == 4 || i == 7) {
            continue;
        }
#endif
        if (!(en & BIT(i))) {
            if (!lo) {
                lo = i;
            }
            hi = i;
        }
    }

    TEST_ASSERT_GREATER_THAN_INT(0, lo);
    TEST_ASSERT_GREATER_THAN_INT(lo, hi);
    *lo_out = lo;
    *hi_out = hi;
}

static void raw_enter(SavedIntcState *st, int lo, int hi, bool swap_sources,
                      bool edge)
{
    st->lo = lo;
    st->hi = hi;
    st->mstat = RV_CLEAR_CSR(mstatus, MSTATUS_MIE);
    st->mtvec = RV_READ_CSR(mtvec);
    st->en = REG_READ(INTC_EN_REG);
    st->type = REG_READ(INTC_TYPE_REG);
    st->clr = REG_READ(INTC_CLR_REG);
    st->thr = REG_READ(INTC_THR_REG);
    st->prio_lo = REG_READ(INTERRUPT_PRIO_REG(lo));
    st->prio_hi = REG_READ(INTERRUPT_PRIO_REG(hi));
#ifdef SOC_INT_PLIC_SUPPORTED
    st->mie = RV_READ_CSR(mie);
#endif

    REG_WRITE(INTC_SRC2_REG, 0);
    REG_WRITE(INTC_SRC3_REG, 0);
    REG_WRITE(INTC_EN_REG, 0);

    uint32_t mask = BIT(lo) | BIT(hi);
    if (edge) {
        REG_WRITE(INTC_TYPE_REG, st->type | mask);
        REG_WRITE(INTC_CLR_REG, mask);
        REG_WRITE(INTC_CLR_REG, 0);
    } else {
        REG_WRITE(INTC_TYPE_REG, st->type & ~mask);
    }

    if (swap_sources) {
        esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_3_SOURCE, lo);
        esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_2_SOURCE, hi);
    } else {
        esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_2_SOURCE, lo);
        esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_3_SOURCE, hi);
    }

    REG_WRITE(INTC_EN_REG, mask);
#ifdef SOC_INT_PLIC_SUPPORTED
    RV_WRITE_CSR(mie, mask);
#endif
    RV_WRITE_CSR(mtvec, ((uint32_t)(uintptr_t)raw_vector_table) | 1u);
}

static void raw_exit(const SavedIntcState *st)
{
    uint32_t mask = BIT(st->lo) | BIT(st->hi);

    REG_WRITE(INTC_SRC2_REG, 0);
    REG_WRITE(INTC_SRC3_REG, 0);
    REG_WRITE(INTC_EN_REG, 0);
    REG_WRITE(INTC_CLR_REG, mask);
    REG_WRITE(INTC_CLR_REG, 0);

    esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_2_SOURCE, 0);
    esp_rom_route_intr_matrix(0, SYS_CPU_INTR_FROM_CPU_3_SOURCE, 0);
    REG_WRITE(INTERRUPT_PRIO_REG(st->lo), st->prio_lo);
    REG_WRITE(INTERRUPT_PRIO_REG(st->hi), st->prio_hi);
    REG_WRITE(INTC_THR_REG, st->thr);
    REG_WRITE(INTC_TYPE_REG, st->type);
    REG_WRITE(INTC_CLR_REG, st->clr);
    REG_WRITE(INTC_EN_REG, st->en);
#ifdef SOC_INT_PLIC_SUPPORTED
    RV_WRITE_CSR(mie, st->mie);
#endif
    RV_WRITE_CSR(mtvec, st->mtvec);
    RV_SET_CSR(mstatus, st->mstat & MSTATUS_MIE);
}

static uint32_t take_one_irq(void)
{
    s_captured_mcause = 0;
    s_trap_count = 0;
    __asm__ volatile (
        "fence\n"
        "csrsi mstatus, 0x8\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "csrci mstatus, 0x8\n"
        : : : "memory"
    );
    if (!s_trap_count) {
        return 0;
    }
    uint32_t mcause = s_captured_mcause;
    return mcause & 0x7FFFFFFFu;
}

static void run_level_pair(int lo, int hi, uint32_t prio_lo, uint32_t prio_hi,
                           uint32_t thr, bool lo_first, bool swap_sources,
                           bool swap_prio_before_unmask,
                           uint32_t expect_first, uint32_t expect_second)
{
    SavedIntcState st;
    raw_enter(&st, lo, hi, swap_sources, false);

    uint32_t lo_reg = swap_sources ? INTC_SRC3_REG : INTC_SRC2_REG;
    uint32_t hi_reg = swap_sources ? INTC_SRC2_REG : INTC_SRC3_REG;

    REG_WRITE(INTERRUPT_PRIO_REG(lo), prio_lo);
    REG_WRITE(INTERRUPT_PRIO_REG(hi), prio_hi);
    REG_WRITE(INTC_THR_REG, thr);

    if (lo_first) {
        REG_WRITE(lo_reg, 1);
        REG_WRITE(hi_reg, 1);
    } else {
        REG_WRITE(hi_reg, 1);
        REG_WRITE(lo_reg, 1);
    }
    (void)REG_READ(lo_reg);
    (void)REG_READ(hi_reg);
    esp_rom_delay_us(2);

    if (swap_prio_before_unmask) {
        REG_WRITE(INTERRUPT_PRIO_REG(lo), prio_hi);
        REG_WRITE(INTERRUPT_PRIO_REG(hi), prio_lo);
        (void)REG_READ(INTERRUPT_PRIO_REG(hi));
        esp_rom_delay_us(2);
    }

    uint32_t first = take_one_irq();
    if (first == (uint32_t)lo) {
        REG_WRITE(lo_reg, 0);
        (void)REG_READ(lo_reg);
    } else if (first == (uint32_t)hi) {
        REG_WRITE(hi_reg, 0);
        (void)REG_READ(hi_reg);
    }
    esp_rom_delay_us(2);

    uint32_t second = take_one_irq();
    REG_WRITE(lo_reg, 0);
    REG_WRITE(hi_reg, 0);
    esp_rom_delay_us(2);
    uint32_t third = take_one_irq();

    raw_exit(&st);

    TEST_ASSERT_EQUAL_UINT32(expect_first, first);
    TEST_ASSERT_EQUAL_UINT32(expect_second, second);
    TEST_ASSERT_EQUAL_UINT32(0, third);
}

static void test_intc_prio_higher_wins(void)
{
    int lo = 0, hi = 0;
    find_free_lines(&lo, &hi);

    /* Higher priority wins regardless of line number */
    run_level_pair(lo, hi, 5, 2, 1, true, false, false, lo, hi);
    run_level_pair(lo, hi, 2, 5, 1, true, false, false, hi, lo);

    /* Max 4-bit priorities (14 vs 15) */
    run_level_pair(lo, hi, 14, 15, 1, true, false, false, hi, lo);
    run_level_pair(lo, hi, 15, 14, 1, true, false, false, lo, hi);
}

static void test_intc_prio_equal_tie_break(void)
{
    int lo = 0, hi = 0;
    find_free_lines(&lo, &hi);

    /* Equal priority breaks ties by lowest CPU line number */
    run_level_pair(lo, hi, 3, 3, 1, true, false, false, lo, hi);
    run_level_pair(lo, hi, 3, 3, 1, false, false, false, lo, hi);
    run_level_pair(lo, hi, 3, 3, 1, true, true, false, lo, hi);
}

static void test_intc_prio_dynamic_update(void)
{
    int lo = 0, hi = 0;
    find_free_lines(&lo, &hi);

    /* Swapping priorities while both lines are already pending */
    run_level_pair(lo, hi, 5, 2, 1, true, false, true, hi, lo);
    run_level_pair(lo, hi, 2, 5, 1, true, false, true, lo, hi);

    /* Raising a masked line's priority while MIE=1 triggers immediately */
    SavedIntcState st;
    raw_enter(&st, lo, hi, false, false);

    REG_WRITE(INTERRUPT_PRIO_REG(lo), 3);
    REG_WRITE(INTERRUPT_PRIO_REG(hi), 2);
    REG_WRITE(INTC_THR_REG, 5);
    REG_WRITE(INTC_SRC2_REG, 1);
    REG_WRITE(INTC_SRC3_REG, 1);
    (void)REG_READ(INTC_SRC3_REG);
    esp_rom_delay_us(2);

    s_captured_mcause = 0;
    s_trap_count = 0;
    RV_SET_CSR(mstatus, MSTATUS_MIE);
    __asm__ volatile ("nop\nnop\nnop\nnop\n" : : : "memory");
    uint32_t masked_traps = s_trap_count;

    REG_WRITE(INTERRUPT_PRIO_REG(hi), 6);
    (void)REG_READ(INTERRUPT_PRIO_REG(hi));
    __asm__ volatile (
        "fence\nnop\nnop\nnop\nnop\nnop\nnop\nnop\nnop\n"
        : : : "memory"
    );
    RV_CLEAR_CSR(mstatus, MSTATUS_MIE);

    uint32_t traps_after_raise = s_trap_count;
    uint32_t mcause_after_raise = s_captured_mcause;
    uint32_t cause_after_raise = mcause_after_raise & 0x7FFFFFFFu;

    REG_WRITE(INTC_SRC3_REG, 0);
    (void)REG_READ(INTC_SRC3_REG);
    esp_rom_delay_us(2);

    uint32_t still_masked = take_one_irq();
    REG_WRITE(INTC_THR_REG, 3);
    (void)REG_READ(INTC_THR_REG);
    esp_rom_delay_us(2);
    uint32_t after_thr_drop = take_one_irq();

    raw_exit(&st);

    TEST_ASSERT_EQUAL_UINT32(0, masked_traps);
    TEST_ASSERT_EQUAL_UINT32(1, traps_after_raise);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)hi, cause_after_raise);
    TEST_ASSERT_EQUAL_UINT32(0, still_masked);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)lo, after_thr_drop);
}

static void test_intc_prio_zero_and_threshold(void)
{
    int lo = 0, hi = 0;
    find_free_lines(&lo, &hi);

    /* Priority 0 fires when threshold is 0 and loses to priority 1 */
    run_level_pair(lo, hi, 0, 1, 0, true, false, false, hi, lo);
    run_level_pair(lo, hi, 1, 0, 0, true, false, false, lo, hi);
    run_level_pair(lo, hi, 0, 0, 0, true, false, false, lo, hi);

    /* Priority 0 is masked when threshold is 1 */
    run_level_pair(lo, hi, 0, 1, 1, true, false, false, hi, 0);
    run_level_pair(lo, hi, 0, 0, 1, true, false, false, 0, 0);
}

static void test_intc_prio_edge_triggered(void)
{
    int lo = 0, hi = 0;
    find_free_lines(&lo, &hi);

    /* Higher-priority latched edge line wins over lower-numbered edge line */
    SavedIntcState st;
    raw_enter(&st, lo, hi, false, true);

    REG_WRITE(INTERRUPT_PRIO_REG(lo), 2);
    REG_WRITE(INTERRUPT_PRIO_REG(hi), 5);
    REG_WRITE(INTC_THR_REG, 1);

    REG_WRITE(INTC_SRC2_REG, 1);
    REG_WRITE(INTC_SRC3_REG, 1);
    (void)REG_READ(INTC_SRC3_REG);
    REG_WRITE(INTC_SRC2_REG, 0);
    REG_WRITE(INTC_SRC3_REG, 0);
    (void)REG_READ(INTC_SRC3_REG);
    esp_rom_delay_us(2);

    uint32_t first = take_one_irq();
    if (first != 0) {
        esp_cpu_intr_edge_ack(first);
    }
    esp_rom_delay_us(2);

    uint32_t second = take_one_irq();
    if (second != 0) {
        esp_cpu_intr_edge_ack(second);
    }
    esp_rom_delay_us(2);

    uint32_t third = take_one_irq();
    raw_exit(&st);

    TEST_ASSERT_EQUAL_UINT32((uint32_t)hi, first);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)lo, second);
    TEST_ASSERT_EQUAL_UINT32(0, third);

    /* Equal-priority latched edge lines break ties by lowest line number */
    raw_enter(&st, lo, hi, false, true);

    REG_WRITE(INTERRUPT_PRIO_REG(lo), 4);
    REG_WRITE(INTERRUPT_PRIO_REG(hi), 4);
    REG_WRITE(INTC_THR_REG, 1);

    REG_WRITE(INTC_SRC3_REG, 1);
    REG_WRITE(INTC_SRC2_REG, 1);
    (void)REG_READ(INTC_SRC2_REG);
    REG_WRITE(INTC_SRC3_REG, 0);
    REG_WRITE(INTC_SRC2_REG, 0);
    (void)REG_READ(INTC_SRC2_REG);
    esp_rom_delay_us(2);

    first = take_one_irq();
    if (first != 0) {
        esp_cpu_intr_edge_ack(first);
    }
    esp_rom_delay_us(2);

    second = take_one_irq();
    if (second != 0) {
        esp_cpu_intr_edge_ack(second);
    }
    esp_rom_delay_us(2);

    third = take_one_irq();
    raw_exit(&st);

    TEST_ASSERT_EQUAL_UINT32((uint32_t)lo, first);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)hi, second);
    TEST_ASSERT_EQUAL_UINT32(0, third);
}

#endif /* defined(__riscv) && !SOC_INT_CLIC_SUPPORTED */

void app_main(void)
{
    UNITY_BEGIN();
#if defined(__riscv) && !SOC_INT_CLIC_SUPPORTED
    RUN_TEST(test_intc_prio_higher_wins);
    RUN_TEST(test_intc_prio_equal_tie_break);
    RUN_TEST(test_intc_prio_dynamic_update);
    RUN_TEST(test_intc_prio_zero_and_threshold);
    RUN_TEST(test_intc_prio_edge_triggered);
#endif
    UNITY_END();
    fflush(stdout);
}
