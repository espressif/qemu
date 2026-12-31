/*
 * Espressif RISC-V CPU
 *
 * Copyright (c) 2023 Espressif Systems (Shanghai) Co. Ltd.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 or
 * (at your option) any later version.
 */
#include "qemu/osdep.h"
#include "qemu/main-loop.h"
#include "qemu/log.h"
#include "qemu/timer.h"
#include "qemu/error-report.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/sysbus.h"
#include "hw/registerfields.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "sysemu/reset.h"
#include "exec/cpu-common.h"
#include "esp_cpu.h"

#define BIT_SET(reg, bit)   ((reg) & BIT_ULL(bit))
#define CLEAR_BIT(reg, bit) do { (reg) &= ~BIT_ULL(bit); } while(0)
#define SET_BIT(reg, bit)   do { (reg) |= BIT_ULL(bit); } while(0)

/* CSR-related */
#define ESP_CPU_CSR_MTVT        0x307
#define ESP_CPU_CSR_PCER_M      0x7E0
#define ESP_CPU_CSR_PCMR_M      0x7E1
#define ESP_CPU_CSR_MCYCLE_M    0x7E2

/* The RISC-V core in QEMU doesn't support the triggers used in ESP32-C3
 * tcontrol is not supported either. So let's override all the debug registers
 */
#define ESP_CPU_CSR_TSELECT     0x7A0
#define ESP_CPU_CSR_TDATA1      0x7A1
#define ESP_CPU_CSR_TDATA2      0x7A2
#define ESP_CPU_CSR_TDATA3      0x7A3
#define ESP_CPU_CSR_TCONTROL    0x7A5


#define ESP_CPU_CSR_PCER_U      0x800
#define ESP_CPU_CSR_PCMR_U      0x801
#define ESP_CPU_CSR_MCYCLE_U    0x802

#define ESP_CPU_CSR_GPIO_OEN    0x803
#define ESP_CPU_CSR_GPIO_IN     0x804
#define ESP_CPU_CSR_GPIO_OUT    0x805

/* Espressif PMA (Physical Memory Attribute) CSR ranges.
 * Only registered when the SOC has PMA (ESP32-C6 and later). */
#define ESP_CPU_CSR_PMACFG0     0xBC0
#define ESP_CPU_CSR_PMACFG15    0xBCF
#define ESP_CPU_CSR_PMAADDR0    0xBD0
#define ESP_CPU_CSR_PMAADDR15   0xBDF

/* PMP entries 16..31. The generic RISC-V target stops at MAX_RISCV_PMPS (16),
 * so these CSRs are absent from its table and any access traps as an illegal
 * instruction. The ESP32-P4 rev3 startup code drives entries up to 31 --
 * see components/esp_hw_support/port/esp32p4/cpu_region_protect.c --
 * so accept and store them here. */
#define ESP_CPU_CSR_PMPCFG4     0x3A4
#define ESP_CPU_CSR_PMPCFG7     0x3A7
#define ESP_CPU_CSR_PMPADDR16   0x3C0
#define ESP_CPU_CSR_PMPADDR31   0x3CF

/* CLIC CSRs (ESP32-C5 / P4 / S31 and other CLIC-capable ESP cores). */
#define ESP_CPU_CSR_UTVT          0x007
#define ESP_CPU_CSR_STVT          0x107
#define ESP_CPU_CSR_SNXTI         0x145
#define ESP_CPU_CSR_SINTSTATUS_A  0x146
#define ESP_CPU_CSR_SINTTHRESH    0x147
#define ESP_CPU_CSR_SSCRATCHCSW   0x148
#define ESP_CPU_CSR_SSCRATCHCSWL  0x149
#define ESP_CPU_CSR_MTVT          0x307
#define ESP_CPU_CSR_MNXTI         0x345
#define ESP_CPU_CSR_MINTSTATUS_A  0x346
#define ESP_CPU_CSR_MINTTHRESH    0x347
#define ESP_CPU_CSR_UINTSTATUS    0xCB1
#define ESP_CPU_CSR_SINTSTATUS    0xDB1
#define ESP_CPU_CSR_MINTSTATUS    0xFB1

/* Machine Hardware Configuration CSR range (mhcr at 0x7C1, mhint at 0x7C5,
 * etc.). */
#define ESP_CPU_CSR_MHCR_FIRST    0x7C0
#define ESP_CPU_CSR_MHCR_LAST     0x7CF

/* mexstatus on the ESP32-C5 lives at the same number as PCMR_M on older
 * cores; we keep both names for clarity at the call sites. */
#define ESP_CPU_CSR_MEXSTATUS     ESP_CPU_CSR_PCMR_M

/* CLIC level fields. All ESP CLIC SOCs have NLBITS = 3: clicintctl[7:5] holds
 * the level and the bits below it read as 1 when computing the level. */
#define ESP_CPU_CLIC_LEVEL_PAD    0x1f
#define ESP_CPU_CLIC_ATTR_SHV     BIT(0)
#define ESP_CPU_MINTSTATUS_MIL_S  24
#define ESP_CPU_MINTSTATUS_SIL_S  8
#define ESP_CPU_MCAUSE_MPIL_S     16
#define ESP_CPU_MCAUSE_MPIL_LEN   8

/* Espressif DSP extension CSRs (see IDF riscv/csr_dsp.h). */
#define ESP_CPU_CSR_DSP_STATE     0x7f3

/* State of the hardware loop and PIE coprocessors (see IDF riscv/csr_esp.h). */
#define ESP_CPU_CSR_HWLP_STATE    0x7f1
#define ESP_CPU_CSR_PIE_STATE     0x7f2
#define ESP_CPU_COPROC_STATE_MASK 0x3
#define ESP_CPU_HWLP_STATE_MASK   0x7   /* STATE[1:0] | URW[2] */
#define ESP_CPU_HWLP_URW          BIT(2)
#define ESP_CPU_CSR_LOOP0_START   0x7c6
#define ESP_CPU_CSR_LOOP0_END     0x7c7
#define ESP_CPU_CSR_LOOP0_COUNT   0x7c8
#define ESP_CPU_CSR_LOOP1_START   0x7c9
#define ESP_CPU_CSR_LOOP1_END     0x7ca
#define ESP_CPU_CSR_LOOP1_COUNT   0x7cb
#define ESP_CPU_CSR_ULOOP0_START  0x8c0
#define ESP_CPU_CSR_ULOOP0_END    0x8c1
#define ESP_CPU_CSR_ULOOP0_COUNT  0x8c2
#define ESP_CPU_CSR_ULOOP1_START  0x8c3
#define ESP_CPU_CSR_ULOOP1_END    0x8c4
#define ESP_CPU_CSR_ULOOP1_COUNT  0x8c5
#define ESP_CPU_CSR_UHWLP_STATE   0x8c6
#define ESP_CPU_HWLP_COUNT_MASK   0x00ffffffU
#define ESP_CPU_CSR_DSP_XACC_L    0x806
#define ESP_CPU_CSR_DSP_XACC_H    0x807
#define ESP_CPU_CSR_DSP_SAR       0x809
#define ESP_CPU_CSR_DSP_STATUS    0x80a

/* Illegal instruction reason, see EXT_ILL_CSR in IDF riscv/vectors.S. */
#define ESP_CPU_CSR_EXT_ILL       0x7f0
#define ESP_CPU_EXT_ILL_RSN_FPU   BIT(0)
#define ESP_CPU_EXT_ILL_RSN_HWLP  BIT(1)
#define ESP_CPU_EXT_ILL_RSN_PIE   BIT(2)


static RISCVException esp_cpu_csr_predicate(CPURISCVState *env, int csrno) {
    return RISCV_EXCP_NONE;
}


static uint64_t esp_cpu_update_cycles(ESPCPUCycleCounter *cc)
{
    /* Let's simulate the cycle count between two reads of MCYCLE thanks to the time API. */
    /* Calculate the time elapsed between now and the previous call */
    uint64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint64_t diff = 0;

    /* If we are not in the first call, calculate the difference */
    if (cc->former_time != 0) {
        /* The divider is in picoseconds, for a more precise result. It would be possible to simpyl return
         * cc->cycles = (now * 1000 / cc->divider). However, doing so would prevent a future implementation
         * of CPU frequency change as the cycles count would go backward as soon as the frequency is higher
         */
        assert(cc->divider != 0);
        const uint64_t num = (now - cc->former_time) * 1000 + cc->former_rem_cycles;
        diff = num / cc->divider;
        /* Store the remaining executed clock cycles that were not taken into account in the division,
         * they will be added back in the next run */
        cc->former_rem_cycles = num % cc->divider;
    }
    cc->former_time = now;
    cc->cycles += diff;

    return cc->cycles;
}


void esp_cpu_set_freq(EspRISCVCPU *cpu, uint32_t freq_hz)
{
    /* The time elapsed so far was spent at the previous frequency */
    esp_cpu_update_cycles(&cpu->cc_machine);
    esp_cpu_update_cycles(&cpu->cc_user);
    cpu->cc_machine.divider = 1000000000000ULL / freq_hz;
    cpu->cc_user.divider = cpu->cc_machine.divider;
}


static uint64_t esp_cpu_get_cycles(ESPCPUCycleCounter *cc)
{
    const uint64_t cycles = esp_cpu_update_cycles(cc);
    const uint64_t now = cc->former_time;

    /*
     * Tight spin loops that poll mcycle (e.g. ets_delay_us) can hold the CPU
     * in translated-block execution indefinitely, starving the QEMU main loop
     * of a chance to fire expired QEMUTimers (systimer alarms, etc.).
     *
     * Directly run expired virtual-clock timers and then kick the CPU out of
     * the current TB so pending interrupts (raised by the timer callbacks)
     * can be delivered.
     */
    {
        static uint64_t last_yield_ns;
        if (now - last_yield_ns >= 50000) {
            last_yield_ns = now;
            /* Timer callbacks expect the BQL, as they have in the main loop */
            BQL_LOCK_GUARD();
            bool ran = qemu_clock_run_timers(QEMU_CLOCK_VIRTUAL);
            if (ran && current_cpu) {
                cpu_exit(current_cpu);
            }
        }
    }

    return cycles;
}


/**
 * Convert the given environment to the an ESP CPU.
 * The environment is the field part of RISCVCPU, so retrieve the RISCVCPU address.
 * In fact, RISCVCPU is overriden as EspRISCVCPU, we can then cast it safely.
 */
static EspRISCVCPU* esp_cpu_riscv_to_cpu(CPURISCVState *env)
{
    // RISCVCPU* riscv = (RISCVCPU*) ((void*) env - offsetof(RISCVCPU, env));
    RISCVCPU* riscv = container_of(env, RISCVCPU, env);
    return ESP_CPU(riscv);
}


static RISCVException esp_cpu_csr_read(CPURISCVState *env, int csrno, target_ulong *ret_value) {
    EspRISCVCPU *s = esp_cpu_riscv_to_cpu(env);

    if (csrno == ESP_CPU_CSR_MCYCLE_U) {
        *ret_value = esp_cpu_get_cycles(&s->cc_user);
    } else if (csrno == ESP_CPU_CSR_MCYCLE_M) {
        *ret_value = esp_cpu_get_cycles(&s->cc_machine);
    } else if (csrno == CSR_MCYCLE || csrno == CSR_CYCLE) {
        *ret_value = (target_ulong)esp_cpu_get_cycles(&s->cc_machine);
    } else if (csrno == CSR_MCYCLEH || csrno == CSR_CYCLEH) {
        *ret_value = (target_ulong)(esp_cpu_get_cycles(&s->cc_machine) >> 32);
    } else if (csrno >= ESP_CPU_CSR_TSELECT && csrno <= ESP_CPU_CSR_TCONTROL) {
        /* Nothing special to do here */
    } else if (csrno >= ESP_CPU_CSR_PMACFG0 && csrno <= ESP_CPU_CSR_PMACFG15) {
        *ret_value = s->pmacfg[csrno - ESP_CPU_CSR_PMACFG0];
    } else if (csrno >= ESP_CPU_CSR_PMAADDR0 && csrno <= ESP_CPU_CSR_PMAADDR15) {
        *ret_value = s->pmaaddr[csrno - ESP_CPU_CSR_PMAADDR0];
    } else if (csrno >= ESP_CPU_CSR_PMPCFG4 && csrno <= ESP_CPU_CSR_PMPCFG7) {
        *ret_value = s->pmpcfg_hi[csrno - ESP_CPU_CSR_PMPCFG4];
    } else if (csrno >= ESP_CPU_CSR_PMPADDR16 && csrno <= ESP_CPU_CSR_PMPADDR31) {
        *ret_value = s->pmpaddr_hi[csrno - ESP_CPU_CSR_PMPADDR16];
    } else if (csrno >= ESP_CPU_CSR_LOOP0_START &&
               csrno <= ESP_CPU_CSR_LOOP1_COUNT &&
               riscv_cpu_cfg(env)->ext_xesploop) {
        if ((env->esp_hwlp.state & ESP_CPU_COPROC_STATE_MASK) == 0) {
            env->esp_ext_ill_pending = ESP_CPU_EXT_ILL_RSN_HWLP;
            return RISCV_EXCP_ILLEGAL_INST;
        }
        int idx = csrno - ESP_CPU_CSR_LOOP0_START;
        int loop = idx / 3;
        switch (idx % 3) {
        case 0:
            *ret_value = env->esp_hwlp.start[loop];
            break;
        case 1:
            *ret_value = env->esp_hwlp.end[loop];
            break;
        default:
            *ret_value = env->esp_hwlp.count[loop];
            break;
        }
    } else if (csrno >= ESP_CPU_CSR_ULOOP0_START &&
               csrno <= ESP_CPU_CSR_UHWLP_STATE) {
        if (!riscv_cpu_cfg(env)->ext_xesploop) {
            return RISCV_EXCP_ILLEGAL_INST;
        }
        if (env->priv == PRV_U && !(env->esp_hwlp.state & ESP_CPU_HWLP_URW)) {
            return RISCV_EXCP_ILLEGAL_INST;
        }
        if (csrno == ESP_CPU_CSR_UHWLP_STATE) {
            *ret_value = env->esp_hwlp.state & ESP_CPU_COPROC_STATE_MASK;
        } else {
            if ((env->esp_hwlp.state & ESP_CPU_COPROC_STATE_MASK) == 0) {
                env->esp_ext_ill_pending = ESP_CPU_EXT_ILL_RSN_HWLP;
                return RISCV_EXCP_ILLEGAL_INST;
            }
            int idx = csrno - ESP_CPU_CSR_ULOOP0_START;
            int loop = idx / 3;
            switch (idx % 3) {
            case 0:
                *ret_value = env->esp_hwlp.start[loop];
                break;
            case 1:
                *ret_value = env->esp_hwlp.end[loop];
                break;
            default:
                *ret_value = env->esp_hwlp.count[loop];
                break;
            }
        }
    } else if (csrno >= ESP_CPU_CSR_MHCR_FIRST && csrno <= ESP_CPU_CSR_MHCR_LAST) {
        *ret_value = s->mhcr[csrno - ESP_CPU_CSR_MHCR_FIRST];
    } else if (csrno == ESP_CPU_CSR_MEXSTATUS) {
        *ret_value = s->mexstatus;
    } else if (csrno == ESP_CPU_CSR_UTVT) {
        *ret_value = s->utvt;
    } else if (csrno == ESP_CPU_CSR_STVT) {
        *ret_value = s->stvt;
    } else if (csrno == ESP_CPU_CSR_SNXTI) {
        *ret_value = s->snxti;
    } else if (csrno == ESP_CPU_CSR_SINTSTATUS_A ||
               csrno == ESP_CPU_CSR_SINTSTATUS) {
        *ret_value = s->mintstatus & 0xFFFFU;
    } else if (csrno == ESP_CPU_CSR_SINTTHRESH) {
        *ret_value = s->sintthresh | s->clic_thresh_pad;
    } else if (csrno == ESP_CPU_CSR_SSCRATCHCSW) {
        *ret_value = s->sscratchcsw;
    } else if (csrno == ESP_CPU_CSR_SSCRATCHCSWL) {
        *ret_value = s->sscratchcswl;
    } else if (csrno == ESP_CPU_CSR_MTVT) {
        *ret_value = s->mtvt;
    } else if (csrno == ESP_CPU_CSR_MNXTI) {
        *ret_value = s->mnxti;
    } else if (csrno == ESP_CPU_CSR_MINTSTATUS_A) {
        *ret_value = s->mintstatus_alt;
    } else if (csrno == ESP_CPU_CSR_MINTTHRESH) {
        *ret_value = s->mintthresh | s->clic_thresh_pad;
    } else if (csrno == ESP_CPU_CSR_UINTSTATUS) {
        *ret_value = s->uintstatus;
    } else if (csrno == ESP_CPU_CSR_MINTSTATUS) {
        *ret_value = s->mintstatus;
    } else if (csrno == ESP_CPU_CSR_HWLP_STATE) {
        *ret_value = env->esp_hwlp.state;
    } else if (csrno == ESP_CPU_CSR_PIE_STATE) {
        const RISCVCPUConfig *cfg = riscv_cpu_cfg(env);
        if (cfg->ext_xespv2p2) {
            *ret_value = (2U << 28) | (2U << 24) |
                         (env->esp_pie.state & ESP_CPU_COPROC_STATE_MASK);
        } else if (cfg->ext_xespv2p1) {
            *ret_value = (2U << 28) | (1U << 24) |
                         (env->esp_pie.state & ESP_CPU_COPROC_STATE_MASK);
        } else {
            *ret_value = 0;
        }
    } else if (csrno == ESP_CPU_CSR_DSP_STATE) {
        *ret_value = s->dsp_state;
    } else if (csrno == ESP_CPU_CSR_DSP_XACC_L) {
        *ret_value = s->dsp_xacc_l;
    } else if (csrno == ESP_CPU_CSR_DSP_XACC_H) {
        *ret_value = s->dsp_xacc_h;
    } else if (csrno == ESP_CPU_CSR_DSP_SAR) {
        *ret_value = s->dsp_sar;
    } else if (csrno == ESP_CPU_CSR_DSP_STATUS) {
        *ret_value = s->dsp_status;
    } else if (csrno == ESP_CPU_CSR_EXT_ILL) {
        *ret_value = s->ext_ill;
    } else {
        *ret_value = 0;
    }
    return RISCV_EXCP_NONE;
}


static RISCVException esp_cpu_csr_write(CPURISCVState *env, int csrno, target_ulong new_value) {
    EspRISCVCPU *s = esp_cpu_riscv_to_cpu(env);

    if (csrno == ESP_CPU_CSR_MCYCLE_U) {
        s->cc_user.cycles = new_value;
    } else if (csrno == ESP_CPU_CSR_MCYCLE_M) {
        s->cc_machine.cycles = new_value;
    } else if (csrno == CSR_MCYCLE) {
        esp_cpu_update_cycles(&s->cc_machine);
        s->cc_machine.cycles = deposit64(s->cc_machine.cycles, 0, 32, new_value);
    } else if (csrno == CSR_MCYCLEH) {
        esp_cpu_update_cycles(&s->cc_machine);
        s->cc_machine.cycles = deposit64(s->cc_machine.cycles, 32, 32, new_value);
    } else if (csrno >= ESP_CPU_CSR_TSELECT && csrno <= ESP_CPU_CSR_TCONTROL) {
        /* Nothing special to do here */
    } else if (csrno >= ESP_CPU_CSR_PMACFG0 && csrno <= ESP_CPU_CSR_PMACFG15) {
        s->pmacfg[csrno - ESP_CPU_CSR_PMACFG0] = (uint32_t)new_value;
    } else if (csrno >= ESP_CPU_CSR_PMAADDR0 && csrno <= ESP_CPU_CSR_PMAADDR15) {
        /* On C6/H2 all 32 bits are writable (4-byte granularity).  C5 has
         * 128-byte granularity (bottom bits hardwired 0); enforce per-SOC
         * masking here if/when this code is exercised on a CLIC SOC. */
        s->pmaaddr[csrno - ESP_CPU_CSR_PMAADDR0] = (uint32_t)new_value;
    } else if (csrno >= ESP_CPU_CSR_PMPCFG4 && csrno <= ESP_CPU_CSR_PMPCFG7) {
        s->pmpcfg_hi[csrno - ESP_CPU_CSR_PMPCFG4] = (uint32_t)new_value;
    } else if (csrno >= ESP_CPU_CSR_PMPADDR16 && csrno <= ESP_CPU_CSR_PMPADDR31) {
        s->pmpaddr_hi[csrno - ESP_CPU_CSR_PMPADDR16] = (uint32_t)new_value;
    } else if (csrno >= ESP_CPU_CSR_LOOP0_START &&
               csrno <= ESP_CPU_CSR_LOOP1_COUNT &&
               riscv_cpu_cfg(env)->ext_xesploop) {
        if ((env->esp_hwlp.state & ESP_CPU_COPROC_STATE_MASK) == 0) {
            env->esp_ext_ill_pending = ESP_CPU_EXT_ILL_RSN_HWLP;
            return RISCV_EXCP_ILLEGAL_INST;
        }
        int idx = csrno - ESP_CPU_CSR_LOOP0_START;
        int loop = idx / 3;
        switch (idx % 3) {
        case 0:
            env->esp_hwlp.start[loop] = (uint32_t)new_value;
            break;
        case 1:
            env->esp_hwlp.end[loop] = (uint32_t)new_value;
            break;
        default:
            env->esp_hwlp.count[loop] = (uint32_t)new_value &
                                        ESP_CPU_HWLP_COUNT_MASK;
            break;
        }
        env->esp_hwlp.state = (env->esp_hwlp.state & ~ESP_CPU_COPROC_STATE_MASK) | 3;
    } else if (csrno >= ESP_CPU_CSR_ULOOP0_START &&
               csrno <= ESP_CPU_CSR_UHWLP_STATE) {
        if (!riscv_cpu_cfg(env)->ext_xesploop) {
            return RISCV_EXCP_ILLEGAL_INST;
        }
        if (env->priv == PRV_U && !(env->esp_hwlp.state & ESP_CPU_HWLP_URW)) {
            return RISCV_EXCP_ILLEGAL_INST;
        }
        if (csrno == ESP_CPU_CSR_UHWLP_STATE) {
            env->esp_hwlp.state = (env->esp_hwlp.state & ~ESP_CPU_COPROC_STATE_MASK) |
                                  ((uint32_t)new_value & ESP_CPU_COPROC_STATE_MASK);
        } else {
            if ((env->esp_hwlp.state & ESP_CPU_COPROC_STATE_MASK) == 0) {
                env->esp_ext_ill_pending = ESP_CPU_EXT_ILL_RSN_HWLP;
                return RISCV_EXCP_ILLEGAL_INST;
            }
            int idx = csrno - ESP_CPU_CSR_ULOOP0_START;
            int loop = idx / 3;
            switch (idx % 3) {
            case 0:
                env->esp_hwlp.start[loop] = (uint32_t)new_value;
                break;
            case 1:
                env->esp_hwlp.end[loop] = (uint32_t)new_value;
                break;
            default:
                env->esp_hwlp.count[loop] = (uint32_t)new_value &
                                            ESP_CPU_HWLP_COUNT_MASK;
                break;
            }
            env->esp_hwlp.state = (env->esp_hwlp.state & ~ESP_CPU_COPROC_STATE_MASK) | 3;
        }
    } else if (csrno >= ESP_CPU_CSR_MHCR_FIRST && csrno <= ESP_CPU_CSR_MHCR_LAST) {
        s->mhcr[csrno - ESP_CPU_CSR_MHCR_FIRST] = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_MEXSTATUS) {
        s->mexstatus = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_UTVT) {
        s->utvt = new_value;
    } else if (csrno == ESP_CPU_CSR_STVT) {
        s->stvt = new_value;
    } else if (csrno == ESP_CPU_CSR_SNXTI) {
        s->snxti = new_value;
    } else if (csrno == ESP_CPU_CSR_SINTSTATUS_A ||
               csrno == ESP_CPU_CSR_SINTSTATUS) {
        /* read-only */
    } else if (csrno == ESP_CPU_CSR_SINTTHRESH) {
        s->sintthresh = (new_value & 0xff) | s->clic_thresh_pad;
    } else if (csrno == ESP_CPU_CSR_SSCRATCHCSW) {
        s->sscratchcsw = new_value;
    } else if (csrno == ESP_CPU_CSR_SSCRATCHCSWL) {
        s->sscratchcswl = new_value;
    } else if (csrno == ESP_CPU_CSR_MTVT) {
        s->mtvt = new_value;
    } else if (csrno == ESP_CPU_CSR_MNXTI) {
        s->mnxti = new_value;
    } else if (csrno == ESP_CPU_CSR_MINTSTATUS_A) {
        s->mintstatus_alt = new_value;
    } else if (csrno == ESP_CPU_CSR_MINTTHRESH) {
        s->mintthresh = (new_value & 0xff) | s->clic_thresh_pad;
    } else if (csrno == ESP_CPU_CSR_UINTSTATUS) {
        s->uintstatus = new_value;
    } else if (csrno == ESP_CPU_CSR_MINTSTATUS) {
        s->mintstatus = new_value;
    } else if (csrno == ESP_CPU_CSR_HWLP_STATE) {
        env->esp_hwlp.state = (uint32_t)new_value & ESP_CPU_HWLP_STATE_MASK;
    } else if (csrno == ESP_CPU_CSR_PIE_STATE) {
        if (has_xespv_p(riscv_cpu_cfg(env))) {
            env->esp_pie.state = (uint32_t)new_value & ESP_CPU_COPROC_STATE_MASK;
        }
    } else if (csrno == ESP_CPU_CSR_DSP_STATE) {
        s->dsp_state = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_DSP_XACC_L) {
        s->dsp_xacc_l = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_DSP_XACC_H) {
        s->dsp_xacc_h = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_DSP_SAR) {
        s->dsp_sar = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_DSP_STATUS) {
        s->dsp_status = (uint32_t)new_value;
    } else if (csrno == ESP_CPU_CSR_EXT_ILL) {
        s->ext_ill = (uint32_t)new_value;
    }

    return RISCV_EXCP_NONE;
}


riscv_csr_operations esp_cpu_csr_ops = {
    .predicate = esp_cpu_csr_predicate,
    .read = esp_cpu_csr_read,
    .write = esp_cpu_csr_write
};


/**
 * Custom mie CSR operations for SOCs (ESP32-C6 and successors) that repurpose
 * the standard RISC-V mie CSR (0x304) as a per-line external-interrupt enable
 * bitmap (MXIE).  Per the ESP32-C6 TRM §1.5.2 (Reg 1.8) and §1.6.2:
 *
 *   - The four CLINT enables stay at their classic positions: USIE bit 0,
 *     MSIE bit 3, UTIE bit 4, MTIE bit 7.
 *   - Bits 1:2, 5:6, 8:31 are MXIE[N] — per-line enables for the 28 external
 *     CPU interrupts.  There is NO standard MEIE; bit 11 is just MXIE[11].
 *   - An external interrupt fires only when *both* the matching MXIE bit in
 *     mie AND the bit in PLIC_MXINT_ENABLE_REG are set ("further needs to be
 *     unmasked at core level by setting the corresponding bit in mie CSR").
 *
 * This override stores writes into `cpu->mie_enabled` (the model's view of
 * the silicon mie register) and notifies the intmatrix so it can refresh per
 * line gating.  We *also* mirror the four standard CLINT bits into the
 * underlying `env->mie` (and force bit 11 / MEIE on) so the parent QEMU
 * RISC-V dispatcher — which still interprets `env->mie` with the architected
 * layout — has consistent state for CLINT interrupts and accepts external
 * IRQs that our intmatrix has already gated via `mie_enabled`.  The MXIE
 * bits are deliberately kept out of `env->mie` because their meaning
 * diverges from the RISC-V standard at those positions (e.g. bit 1 is
 * MXIE[1] on the C6 but SSIE in the standard, bit 11 is MXIE[11] but MEIE
 * in the standard, etc.).
 */
#define ESP_CPU_MIE_CLINT_MASK \
    (BIT(0) /* USIE */ | BIT(3) /* MSIE */ | BIT(4) /* UTIE */ | BIT(7) /* MTIE */)

static RISCVException esp_cpu_mie_csr_read(CPURISCVState *env, int csrno,
                                           target_ulong *ret_value)
{
    EspRISCVCPU *s = esp_cpu_riscv_to_cpu(env);
    *ret_value = s->mie_enabled;
    return RISCV_EXCP_NONE;
}

static RISCVException esp_cpu_mie_csr_write(CPURISCVState *env, int csrno,
                                            target_ulong new_value)
{
    EspRISCVCPU *s = esp_cpu_riscv_to_cpu(env);
    s->mie_enabled = (uint32_t) new_value;
    /* Only the standard CLINT bits propagate into env->mie; the rest
     * (MXIE per-line enables on the C6) live solely in mie_enabled and
     * are honoured by the intmatrix.  MEIE (bit 11) is forced on so the
     * parent dispatcher's `mie & mip` check accepts external IRQs that
     * the intmatrix has already validated. */
    env->mie &= ~ESP_CPU_MIE_CLINT_MASK;
    env->mie |= (new_value & ESP_CPU_MIE_CLINT_MASK) | MIP_MEIP;
    if (s->mie_changed_cb) {
        s->mie_changed_cb(s->mie_changed_opaque);
    }
    return RISCV_EXCP_NONE;
}

static riscv_csr_operations esp_cpu_mie_csr_ops = {
    .predicate = esp_cpu_csr_predicate,
    .read = esp_cpu_mie_csr_read,
    .write = esp_cpu_mie_csr_write,
};

/*
 * CLIC v0.9 aliases scause.SPP (bit 28) and scause.SPIE (bit 27) to
 * sstatus.SPP and sstatus.SPIE. Linux's ESP32-S31 __switch_to relies on
 * writing scause with CAUSE_CLIC_SPP before sret to stay in S-mode.
 */
static riscv_csr_operations orig_scause_csr_ops;

static RISCVException esp_cpu_scause_csr_predicate(CPURISCVState *env,
                                                   int csrno)
{
    if (orig_scause_csr_ops.predicate) {
        return orig_scause_csr_ops.predicate(env, csrno);
    }
    return RISCV_EXCP_NONE;
}

static RISCVException esp_cpu_scause_csr_read(CPURISCVState *env, int csrno,
                                              target_ulong *ret_value)
{
    RISCVException ret = orig_scause_csr_ops.read(env, csrno, ret_value);
    if (ret != RISCV_EXCP_NONE) {
        return ret;
    }

    EspRISCVCPU *s = (EspRISCVCPU *)object_dynamic_cast(OBJECT(env_cpu(env)),
                                                        TYPE_ESP_RISCV_CPU);
    if (s && s->clic_ext_irq && s->clic_nmbits >= 1) {
        target_ulong val = *ret_value & ~(BIT(28) | BIT(27));
        if (get_field(env->mstatus, MSTATUS_SPP)) {
            val |= BIT(28);
        }
        if (get_field(env->mstatus, MSTATUS_SPIE)) {
            val |= BIT(27);
        }
        *ret_value = val;
    }
    return RISCV_EXCP_NONE;
}

static RISCVException esp_cpu_scause_csr_write(CPURISCVState *env, int csrno,
                                               target_ulong new_value)
{
    RISCVException ret = orig_scause_csr_ops.write(env, csrno, new_value);
    if (ret != RISCV_EXCP_NONE) {
        return ret;
    }

    EspRISCVCPU *s = (EspRISCVCPU *)object_dynamic_cast(OBJECT(env_cpu(env)),
                                                        TYPE_ESP_RISCV_CPU);
    if (s && s->clic_ext_irq && s->clic_nmbits >= 1) {
        env->mstatus = set_field(env->mstatus, MSTATUS_SPP,
                                 (new_value >> 28) & 1);
        env->mstatus = set_field(env->mstatus, MSTATUS_SPIE,
                                 (new_value >> 27) & 1);
    }
    return RISCV_EXCP_NONE;
}

static riscv_csr_operations esp_cpu_scause_csr_ops = {
    .predicate = esp_cpu_scause_csr_predicate,
    .read = esp_cpu_scause_csr_read,
    .write = esp_cpu_scause_csr_write,
};

void esp_cpu_set_mie_changed_cb(EspRISCVCPU *cpu,
                                void (*cb)(void *opaque),
                                void *opaque)
{
    cpu->mie_changed_cb = cb;
    cpu->mie_changed_opaque = opaque;
}

void esp_cpu_set_clic_shv_ack_cb(EspRISCVCPU *cpu,
                                 void (*cb)(void *opaque, uint32_t line),
                                 void *opaque)
{
    cpu->clic_shv_ack_cb = cb;
    cpu->clic_shv_ack_opaque = opaque;
}

void esp_cpu_set_intc_claim_cb(EspRISCVCPU *cpu,
                               void (*cb)(void *opaque, uint32_t line),
                               void *opaque)
{
    cpu->intc_claim_cb = cb;
    cpu->intc_claim_opaque = opaque;
}

void esp_cpu_set_irq_prio(EspRISCVCPU *cpu, uint32_t line, uint8_t prio)
{
    assert(line <= ESP_CPU_INT_LINES);
    if (line == 0) {
        return;
    }
    cpu->irq_prio[line] = prio;
}


static int esp_cpu_clic_line_mode(EspRISCVCPU *cpu, uint32_t line)
{
    if (!cpu->clic_ext_irq || cpu->clic_nmbits == 0) {
        return PRV_M;
    }
    return ((cpu->clic_line_attr[line] >> 6) == 1) ? PRV_S : PRV_M;
}

static void esp_cpu_update_parent_irq(EspRISCVCPU *cpu)
{
    bool m_pending = false;
    bool s_pending = false;

    if (cpu->irq_lines != 0) {
        if (!cpu->clic_ext_irq || cpu->clic_nmbits == 0) {
            m_pending = true;
        } else {
            for (uint32_t i = 1; i <= ESP_CPU_INT_LINES_MAX; i++) {
                if (!BIT_SET(cpu->irq_lines, i)) {
                    continue;
                }
                if (esp_cpu_clic_line_mode(cpu, i) == PRV_S) {
                    s_pending = true;
                } else {
                    m_pending = true;
                }
            }
        }
    }

    qemu_set_irq(cpu->parent_irq, m_pending ? 1 : 0);
    if (cpu->parent_s_irq) {
        qemu_set_irq(cpu->parent_s_irq, s_pending ? 1 : 0);
    }
}

/**
 * Function called when an interrupt is incoming.
 */
static void esp_cpu_irq_handler(void *opaque, int n, int level)
{
    EspRISCVCPU *cpu = (EspRISCVCPU*) opaque;

    assert(n <= ESP_CPU_INT_LINES_MAX);

    if (n == 0) {
        return;
    }

    if (level != 0) {
        SET_BIT(cpu->irq_lines, n);
    } else {
        CLEAR_BIT(cpu->irq_lines, n);
    }

    esp_cpu_update_parent_irq(cpu);
}


static uint8_t esp_cpu_clic_get_mil(EspRISCVCPU *cpu)
{
    return extract32(cpu->mintstatus, ESP_CPU_MINTSTATUS_MIL_S, 8);
}

static uint8_t esp_cpu_clic_get_sil(EspRISCVCPU *cpu)
{
    return extract32(cpu->mintstatus, ESP_CPU_MINTSTATUS_SIL_S, 8);
}


void esp_cpu_clic_set_line(EspRISCVCPU *cpu, uint32_t line, uint8_t attr, uint8_t ctl)
{
    assert(line <= ESP_CPU_INT_LINES_MAX);
    cpu->clic_line_attr[line] = attr;
    cpu->clic_line_ctl[line] = ctl;
    esp_cpu_update_parent_irq(cpu);
}

void esp_cpu_clic_set_cfg(EspRISCVCPU *cpu, uint8_t nmbits)
{
    cpu->clic_nmbits = nmbits;
    esp_cpu_update_parent_irq(cpu);
}


/**
 * Pick the line to take on a CLIC core for target privilege mode (PRV_M or
 * PRV_S): the highest level above both current interrupt level and threshold,
 * and among equal levels the highest line number.
 */
static uint32_t esp_cpu_clic_select_irq_cause_mode(EspRISCVCPU *cpu, int mode)
{
    const uint8_t cur_il = (mode == PRV_S) ? esp_cpu_clic_get_sil(cpu)
                                           : esp_cpu_clic_get_mil(cpu);
    const uint8_t thresh_csr = (mode == PRV_S) ? cpu->sintthresh
                                               : cpu->mintthresh;
    const uint8_t threshold = MAX(cur_il, thresh_csr) | ESP_CPU_CLIC_LEVEL_PAD;
    uint32_t cause = 0;
    uint8_t best_level = 0;

    for (uint32_t i = 1; i <= ESP_CPU_INT_LINES_MAX; i++) {
        if (!BIT_SET(cpu->irq_lines, i)) {
            continue;
        }
        if (esp_cpu_clic_line_mode(cpu, i) != mode) {
            continue;
        }
        const uint8_t level = cpu->clic_line_ctl[i] | ESP_CPU_CLIC_LEVEL_PAD;
        if (level > threshold && level >= best_level) {
            cause = i;
            best_level = level;
        }
    }

    return cause;
}


/**
 * mret on a CLIC core restores the interrupt level saved in mcause.mpil. IDF relies
 * on this: its handler restores mcause before returning and never lowers mil itself.
 */
static void esp_cpu_clic_mret(CPURISCVState *env)
{
    EspRISCVCPU *cpu = esp_cpu_riscv_to_cpu(env);
    const uint32_t mpil = extract32(env->mcause, ESP_CPU_MCAUSE_MPIL_S,
                                    ESP_CPU_MCAUSE_MPIL_LEN);

    cpu->mintstatus = deposit32(cpu->mintstatus, ESP_CPU_MINTSTATUS_MIL_S,
                                8, mpil);
}

static void esp_cpu_clic_sret(CPURISCVState *env)
{
    EspRISCVCPU *cpu = esp_cpu_riscv_to_cpu(env);
    const uint32_t spil = extract32(env->scause, ESP_CPU_MCAUSE_MPIL_S,
                                    ESP_CPU_MCAUSE_MPIL_LEN);

    cpu->mintstatus = deposit32(cpu->mintstatus, ESP_CPU_MINTSTATUS_SIL_S,
                                8, spil);
}


static bool esp_cpu_insn_is_fpu(uint32_t insn)
{
    if ((insn & 3) != 3) {
        /* RV32 C.FLW, C.FSW, C.FLWSP and C.FSWSP */
        const uint32_t funct3 = (insn >> 13) & 7;
        return (insn & 1) == 0 && (funct3 == 3 || funct3 == 7);
    }

    switch (insn & 0x7f) {
    case 0x07: /* LOAD-FP */
    case 0x27: /* STORE-FP */
    case 0x43: /* MADD */
    case 0x47: /* MSUB */
    case 0x4b: /* NMSUB */
    case 0x4f: /* NMADD */
    case 0x53: /* OP-FP */
        return true;
    case 0x73: { /* SYSTEM: CSR accesses to fflags (1), frm (2), fcsr (3) */
        const uint32_t funct3 = (insn >> 12) & 7;
        const uint32_t csrno = insn >> 20;
        return (funct3 & 3) != 0 && csrno >= 1 && csrno <= 3;
    }
    default:
        return false;
    }
}


/**
 * Called for synchronous exceptions only, esp_cpu_exec_interrupt handles interrupts.
 * An exception leaves mil unchanged, but mcause.mpil must still record it so that
 * the mret ending the exception handler restores the same level.
 */
static void esp_cpu_do_interrupt(CPUState *cs)
{
    EspRISCVCPU *cpu = ESP_CPU(cs);
    CPURISCVState *env = &cpu->parent_obj.env;
    const bool semihost = cs->exception_index == RISCV_EXCP_SEMIHOST;

    /* IDF enables FPU/HWLP/PIE lazily, based on the reason in CSR 0x7f0 */
    if (cs->exception_index == RISCV_EXCP_ILLEGAL_INST) {
        if (env->esp_ext_ill_pending) {
            cpu->ext_ill |= env->esp_ext_ill_pending;
            env->esp_ext_ill_pending = 0;
        } else if (get_field(env->mstatus, MSTATUS_FS) == EXT_STATUS_DISABLED &&
                   esp_cpu_insn_is_fpu(env->bins)) {
            cpu->ext_ill |= ESP_CPU_EXT_ILL_RSN_FPU;
        }
    }

    riscv_cpu_do_interrupt(cs);

    /* A semihosting call returns to the guest without taking a trap */
    if (cpu->clic_ext_irq && !semihost) {
        if (env->priv == PRV_M) {
            env->mcause = deposit32(env->mcause, ESP_CPU_MCAUSE_MPIL_S,
                                    ESP_CPU_MCAUSE_MPIL_LEN,
                                    esp_cpu_clic_get_mil(cpu));
        } else if (env->priv == PRV_S && cpu->clic_nmbits >= 1) {
            env->scause = deposit32(env->scause, ESP_CPU_MCAUSE_MPIL_S,
                                    ESP_CPU_MCAUSE_MPIL_LEN,
                                    esp_cpu_clic_get_sil(cpu));
        }
    }
}


static uint32_t esp_cpu_select_irq_cause(EspRISCVCPU *cpu)
{
    if (cpu->clic_ext_irq) {
        return esp_cpu_clic_select_irq_cause_mode(cpu, PRV_M);
    }

    /*
     * Select the highest-priority asserted line (1..31). Equal priorities
     * break ties by lowest line number (C3 TRM 1.5, C6 TRM 1.6.2).
     */
    uint32_t cause = 0;
    int best_prio = -1;

    for (uint32_t i = 1; i <= ESP_CPU_INT_LINES; i++) {
        if (!BIT_SET(cpu->irq_lines, i)) {
            continue;
        }
        int prio = cpu->irq_prio[i];
        if (prio > best_prio) {
            cause = i;
            best_prio = prio;
        }
    }

    return cause;
}

/**
 * On ESP32-C6 the MIE CSR is repurposed as a per-line enable bitmask, so the
 * standard RISC-V MIE.MEIE bit (11) is never set.  The default has_work /
 * cpu_exec_halt check (mip & mie) would therefore fail, causing WFI to
 * never wake even when an external interrupt is pending.
 */
static bool esp_cpu_has_work(CPUState *cs)
{
    EspRISCVCPU *cpu = ESP_CPU(cs);

    if (cpu->stalled) {
        return false;
    }

    if (cpu->irq_lines != 0 || (cs->interrupt_request & CPU_INTERRUPT_HARD)) {
        return true;
    }

    EspRISCVCPUClass *klass = ESP_CPU_GET_CLASS(cpu);
    return klass->parent_has_work(cs);
}


/**
 * TCG operation called when the CPU has to actually jump to the interrupt handler.
 */
static bool esp_cpu_exec_interrupt(CPUState *cs, int interrupt_request)
{
    EspRISCVCPU *cpu = ESP_CPU(cs);
    EspRISCVCPUClass *klass = ESP_CPU_GET_CLASS(cpu);
    CPURISCVState *env = &cpu->parent_obj.env;
    const uint32_t m_cause = esp_cpu_select_irq_cause(cpu);

    if (m_cause != 0) {
        target_ulong saved_mie = 0;
        const bool force_meie = cpu->mie_as_bitmap || cpu->clic_ext_irq;
        if (force_meie) {
            saved_mie = env->mie;
            env->mie = (env->mie | MIP_MEIP) & ~MIP_SEIP;
        }

        const bool accepted =
            klass->parent_exec_interrupt(cs, interrupt_request);

        if (force_meie) {
            env->mie = saved_mie;
        }

        if (accepted) {
            unsigned mode = env->mtvec & 3;

            env->mcause = RISCV_EXCP_INT_FLAG | m_cause;

            if (cpu->clic_ext_irq) {
                const uint8_t level =
                    cpu->clic_line_ctl[m_cause] | ESP_CPU_CLIC_LEVEL_PAD;

                env->mcause = deposit32(env->mcause, ESP_CPU_MCAUSE_MPIL_S,
                                        ESP_CPU_MCAUSE_MPIL_LEN,
                                        esp_cpu_clic_get_mil(cpu));
                cpu->mintstatus = deposit32(cpu->mintstatus,
                                            ESP_CPU_MINTSTATUS_MIL_S, 8, level);

                if (cpu->clic_line_attr[m_cause] & ESP_CPU_CLIC_ATTR_SHV) {
                    if (cpu->clic_shv_ack_cb) {
                        cpu->clic_shv_ack_cb(cpu->clic_shv_ack_opaque, m_cause);
                    }
                    uint32_t handler = 0;
                    cpu_memory_rw_debug(cs, cpu->mtvt + 4 * m_cause,
                                        (uint8_t *)&handler, 4, false);
                    env->pc = le32_to_cpu(handler);
                } else {
                    env->pc = (env->mtvec >> 6) << 6;
                }
            } else {
                if (cpu->intc_claim_cb) {
                    cpu->intc_claim_cb(cpu->intc_claim_opaque, m_cause);
                }
                target_ulong base = env->mtvec >> 2 << 2;
                env->pc = base + (mode == 1 ? 4 * m_cause : 0);
            }
            return true;
        }
    }

    /* S-mode CLIC interrupts (when cliccfg.nmbits >= 1) */
    if (cpu->clic_ext_irq && cpu->clic_nmbits >= 1 && cpu->parent_s_irq) {
        const uint32_t s_cause =
            esp_cpu_clic_select_irq_cause_mode(cpu, PRV_S);

        if (s_cause != 0 &&
            (env->priv < PRV_S ||
             (env->priv == PRV_S && get_field(env->mstatus, MSTATUS_SIE)))) {
            target_ulong saved_mie = env->mie;
            target_ulong saved_mideleg = env->mideleg;

            env->mie = (env->mie | MIP_SEIP) & ~MIP_MEIP;
            env->mideleg |= MIP_SEIP;

            const bool accepted =
                klass->parent_exec_interrupt(cs, interrupt_request);

            env->mie = saved_mie;
            env->mideleg = saved_mideleg;

            if (accepted && env->priv == PRV_S) {
                const uint8_t level =
                    cpu->clic_line_ctl[s_cause] | ESP_CPU_CLIC_LEVEL_PAD;

                env->scause = RISCV_EXCP_INT_FLAG | s_cause;
                env->scause = deposit32(env->scause, ESP_CPU_MCAUSE_MPIL_S,
                                        ESP_CPU_MCAUSE_MPIL_LEN,
                                        esp_cpu_clic_get_sil(cpu));
                cpu->mintstatus = deposit32(cpu->mintstatus,
                                            ESP_CPU_MINTSTATUS_SIL_S, 8, level);

                if (cpu->clic_line_attr[s_cause] & ESP_CPU_CLIC_ATTR_SHV) {
                    if (cpu->clic_shv_ack_cb) {
                        cpu->clic_shv_ack_cb(cpu->clic_shv_ack_opaque, s_cause);
                    }
                    uint32_t handler = 0;
                    cpu_memory_rw_debug(cs, cpu->stvt + 4 * s_cause,
                                        (uint8_t *)&handler, 4, false);
                    env->pc = le32_to_cpu(handler);
                } else {
                    env->pc = (env->stvec >> 6) << 6;
                }
                return true;
            }
        }
    }

    return false;
}


/**
 * Taken from `cpu.c`, as this function is private in that file
 */
static void set_misa(CPURISCVState *env, RISCVMXL mxl, uint32_t ext)
{
    env->misa_ext_mask = env->misa_ext = ext;
}

static void esp_cpu_reset(void *opaque)
{
    EspRISCVCPU *cpu = opaque;
    cpu->irq_lines = 0;
    memset(cpu->irq_prio, 0, sizeof(cpu->irq_prio));
    cpu->mie_enabled = 0;
    memset(cpu->pmacfg, 0, sizeof(cpu->pmacfg));
    memset(cpu->pmaaddr, 0, sizeof(cpu->pmaaddr));
    memset(cpu->pmpcfg_hi, 0, sizeof(cpu->pmpcfg_hi));
    memset(cpu->pmpaddr_hi, 0, sizeof(cpu->pmpaddr_hi));
    memset(cpu->mhcr, 0, sizeof(cpu->mhcr));
    cpu->mexstatus = 0;
    memset(&cpu->parent_obj.env.esp_hwlp, 0, sizeof(cpu->parent_obj.env.esp_hwlp));
    memset(&cpu->parent_obj.env.esp_pie, 0, sizeof(cpu->parent_obj.env.esp_pie));
    cpu->parent_obj.env.esp_pie.cfg = ESP_PIE_CFG_RESET;
    cpu->parent_obj.env.esp_ext_ill_pending = 0;
    cpu->dsp_state = 0;
    cpu->dsp_xacc_l = 0;
    cpu->dsp_xacc_h = 0;
    cpu->dsp_sar = 0;
    cpu->dsp_status = 0;
    cpu->ext_ill = 0;
    cpu->utvt = 0;
    cpu->stvt = 0;
    cpu->snxti = 0;
    cpu->sintthresh = cpu->clic_thresh_pad;
    cpu->sscratchcsw = 0;
    cpu->sscratchcswl = 0;
    cpu->mtvt = 0;
    cpu->mnxti = 0;
    cpu->mintstatus_alt = 0;
    cpu->mintthresh = cpu->clic_thresh_pad;
    cpu->uintstatus = 0;
    cpu->mintstatus = 0;
    cpu->clic_nmbits = 0;
    memset(cpu->clic_line_attr, 0, sizeof(cpu->clic_line_attr));
    memset(cpu->clic_line_ctl, 0, sizeof(cpu->clic_line_ctl));
    cpu->cc_machine.cycles = 0;
    cpu->cc_machine.former_time = 0;
    cpu->cc_machine.former_rem_cycles = 0;
    cpu->cc_user.cycles = 0;
    cpu->cc_user.former_time = 0;
    cpu->cc_user.former_rem_cycles = 0;
    qemu_irq_lower(cpu->parent_irq);
    if (cpu->parent_s_irq) {
        qemu_irq_lower(cpu->parent_s_irq);
    }
    cpu_reset(CPU(cpu));
    /* Preload mie on mie_as_bitmap SoCs across resets, including under qtest
     * where TCG does not run to enable ext_zicsr. */
    if (cpu->mie_as_bitmap) {
        esp_cpu_mie_csr_write(&cpu->parent_obj.env, CSR_MIE, 0xFFFFFFFFu);
    }
}

static void esp_cpu_realize(DeviceState *dev, Error **errp)
{
    EspRISCVCPU *espcpu = ESP_CPU(dev);
    EspRISCVCPUClass *klass = ESP_CPU_GET_CLASS(dev);

    espcpu->parent_obj.env.mhartid = espcpu->hartid_base;
    qemu_register_reset(esp_cpu_reset, espcpu);

    klass->parent_realize(dev, errp);

    uint64_t claim_mask = MIP_MEIP;
    if (espcpu->parent_obj.env.misa_ext & RVS) {
        claim_mask |= MIP_SEIP;
        espcpu->parent_s_irq = qdev_get_gpio_in(DEVICE(espcpu), IRQ_S_EXT);
    }
    if (riscv_cpu_claim_interrupts(&espcpu->parent_obj, claim_mask) < 0) {
        error_report("MIP_MEIP/MIP_SEIP already claimed");
        exit(1);
    }

    /* PMA (Physical Memory Attribute) CSRs: Espressif extension used by the
     * ESP32-C6 (and later) IDF startup code to configure memory region access
     * permissions.  Only register them when the SOC is known to support PMA,
     * since the ESP32-C3 also uses this `esp_cpu` implementation but doesn't
     * implement PMA in hardware. */
    if (espcpu->has_pma) {
        for (int i = ESP_CPU_CSR_PMACFG0; i <= ESP_CPU_CSR_PMAADDR15; i++) {
            riscv_set_csr_ops(i, &esp_cpu_csr_ops);
        }
    }

    if (espcpu->has_pmp32) {
        for (int i = ESP_CPU_CSR_PMPCFG4; i <= ESP_CPU_CSR_PMPCFG7; i++) {
            riscv_set_csr_ops(i, &esp_cpu_csr_ops);
        }
        for (int i = ESP_CPU_CSR_PMPADDR16; i <= ESP_CPU_CSR_PMPADDR31; i++) {
            riscv_set_csr_ops(i, &esp_cpu_csr_ops);
        }
    }

    /* On SOCs that repurpose mie as a per-line external-interrupt enable
     * bitmap (ESP32-C6 and later), install our custom mie CSR ops.  Done
     * here in realize (not init) so the C3, which uses the same EspRISCVCPU
     * type but with mie_as_bitmap=false, retains the stock RISC-V semantics
     * for mie.MEIE. */
    if (espcpu->mie_as_bitmap) {
        riscv_set_csr_ops(CSR_MIE, &esp_cpu_mie_csr_ops);
    }

    if (espcpu->clic_ext_irq) {
        espcpu->parent_obj.env.mret_hook = esp_cpu_clic_mret;
        espcpu->parent_obj.env.sret_hook = esp_cpu_clic_sret;
        if (!orig_scause_csr_ops.read) {
            riscv_get_csr_ops(CSR_SCAUSE, &orig_scause_csr_ops);
            riscv_set_csr_ops(CSR_SCAUSE, &esp_cpu_scause_csr_ops);
        }
    }
}

static struct TCGCPUOps tcg_ops = { 0 };

static void esp_cpu_override_tcg_interrupts(Object *obj)
{
    EspRISCVCPUClass *klass = ESP_CPU_GET_CLASS(obj);
    CPUClass *cc = CPU_CLASS(klass);
    EspRISCVCPUClass *cpuclass = ESP_CPU_CLASS(klass);

    /* `tcg_ops` and the class are shared by every instance, but instance_init
     * runs once per CPU. On a dual-core SOC the second pass would copy the
     * already-patched table onto itself and latch esp_cpu_exec_interrupt as
     * its own parent, recursing until the stack is exhausted. Under non-TCG
     * accelerators such as qtest, `cc->tcg_ops` is NULL. */
    if (!cc->tcg_ops || cc->tcg_ops == &tcg_ops) {
        return;
    }

    /* The goal of this RISC-V CPU child class is to override the way interrupts are handled.
     * In theory, it would be enough to override `do_interrupt` function from the CPU's TCGCPUOps
     * structure, however, in practice, we have to override `riscv_cpu_exec_interrupt` function.
     * This is due to the fact that the RISC-V implementation doesn't call the `do_interrupt` routine
     * from its TCGCPUOps routine, but directly calls its `riscv_cpu_do_interrupt` function.
     * As that structure may be constant, we have to copy it in order to replace one of its field. */
    memcpy(&tcg_ops, cc->tcg_ops, sizeof(struct TCGCPUOps));

    /* Copy the parent's exec_interrupt function as we will execute it later */
    cpuclass->parent_exec_interrupt = tcg_ops.cpu_exec_interrupt;

    /* Replace with our overridden implementations */
    tcg_ops.cpu_exec_interrupt = esp_cpu_exec_interrupt;
    tcg_ops.do_interrupt = esp_cpu_do_interrupt;
    tcg_ops.cpu_exec_halt = esp_cpu_has_work;
    cc->tcg_ops = &tcg_ops;
}

static void esp_cpu_init(Object *obj)
{
    EspRISCVCPU *s = ESP_CPU(obj);
    RISCVCPU *cpu = RISCV_CPU(obj);
    CPURISCVState *env = &cpu->env;
    set_misa(env, MXL_RV32, RVI | RVM | RVC);
    /* Zawrs extension is enabled by default, but depends on "A" extension which isn't present on C3 */
    cpu->cfg.ext_zawrs = false;
    /* Zfa extension is enabled by default, but depends on "F" extension which isn't present on C3 */
    cpu->cfg.ext_zfa = false;

    /* Since the TCG operations are now separated from the standard RISC-V CPU, we have to override
     * the TCG operations in this init function instead of the class init */
    esp_cpu_override_tcg_interrupts(obj);

    /* Initialize the IRQ lines */
    qdev_init_gpio_in_named_with_opaque(DEVICE(s),
                                        esp_cpu_irq_handler, s,
                                        ESP_CPU_IRQ_LINES_NAME,
                                        ESP_CPU_INT_LINES_MAX + 1);

    /* Initialize the parent IRQ line that will be used to notify the parent class when an interrupt
     * request is incoming. */
    s->parent_irq = qdev_get_gpio_in(DEVICE(s), IRQ_M_EXT);

    /* Set the user operations: ESP32-C3/C6 ROMs write to User Trap Setup CSRs
     * (ustatus, uie, utvec) and User Trap Handling CSRs during early boot.
     * Register all of them so they don't trigger illegal instruction exceptions. */
    riscv_set_csr_ops(CSR_USTATUS, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UIE, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UTVEC, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_USCRATCH, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UEPC, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UCAUSE, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UTVAL, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_UIP, &esp_cpu_csr_ops);

    /* Override debug CSRs as they are not all supported by QEMU's RISC-V core */
    for (int i = ESP_CPU_CSR_TSELECT; i <= ESP_CPU_CSR_TCONTROL; i++) {
        riscv_set_csr_ops(i, &esp_cpu_csr_ops);
    }

    /* CLIC-related CSRs (ESP32-C5 uses CLIC interrupt controller).  Always
     * registered (zero cost on PLIC SOCs since the guest never touches
     * them); the CSRs are read/written through the typed fields above. */
    riscv_set_csr_ops(ESP_CPU_CSR_UTVT,         &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_STVT,         &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SNXTI,        &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SINTSTATUS_A, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SINTTHRESH,   &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SSCRATCHCSW,  &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SSCRATCHCSWL, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MTVT,         &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MNXTI,        &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MINTSTATUS_A, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MINTTHRESH,   &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_UINTSTATUS,   &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_SINTSTATUS,   &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MINTSTATUS,   &esp_cpu_csr_ops);

    /* Coprocessor state CSRs (ESP32-P4 / ESP32-S31).  Always registered; other
     * SOCs never touch them. */
    riscv_set_csr_ops(ESP_CPU_CSR_HWLP_STATE, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_PIE_STATE,  &esp_cpu_csr_ops);
    for (int i = ESP_CPU_CSR_ULOOP0_START; i <= ESP_CPU_CSR_UHWLP_STATE; i++) {
        riscv_set_csr_ops(i, &esp_cpu_csr_ops);
    }

    /* DSP extension CSRs (ESP32-H4 / P4).  Always registered; non-DSP SOCs
     * never touch them.  Default state 0 (Off) lets ISR probes skip the
     * DSP save/restore path. */
    riscv_set_csr_ops(ESP_CPU_CSR_DSP_STATE,  &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_DSP_XACC_L, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_DSP_XACC_H, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_DSP_SAR,    &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_DSP_STATUS, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_EXT_ILL,    &esp_cpu_csr_ops);

    /* Machine Hardware Configuration CSRs (ESP32-C5 branch predictor, etc.)
     * 0x7C0..0x7CF; backed by `mhcr[16]`. */
    for (int i = ESP_CPU_CSR_MHCR_FIRST; i <= ESP_CPU_CSR_MHCR_LAST; i++) {
        riscv_set_csr_ops(i, &esp_cpu_csr_ops);
    }

    /* Register all non-standard Control and Status registers */
    riscv_set_csr_ops(ESP_CPU_CSR_PCER_M, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_PCMR_M, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MCYCLE_M, &esp_cpu_csr_ops);

    riscv_set_csr_ops(ESP_CPU_CSR_PCER_U, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_PCMR_U, &esp_cpu_csr_ops);
    riscv_set_csr_ops(ESP_CPU_CSR_MCYCLE_U, &esp_cpu_csr_ops);

    /*
     * Override the standard RISC-V mcycle/mcycleh CSRs.  The default PMU
     * handler returns raw icount (instruction count) which does not match
     * the target CPU frequency.  Route through esp_cpu_get_cycles so that
     * ROM functions like ets_delay_us see a cycle rate that matches the
     * configured clock (e.g. 96 MHz for ESP32-H2).
     * The cycle/cycleh aliases return the host TSC by default. IDF reads them
     * on SOCs without the 0x7E2 performance counter.
     */
    riscv_set_csr_ops(CSR_MCYCLE, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_MCYCLEH, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_CYCLE, &esp_cpu_csr_ops);
    riscv_set_csr_ops(CSR_CYCLEH, &esp_cpu_csr_ops);

    s->cc_machine = (ESPCPUCycleCounter) {
        .divider = 6250,   /* 6.25ns per instruction at 160MHz. */
    };
    s->cc_user = (ESPCPUCycleCounter) {
        .divider = 6250,   /* Should be using the target configured CPU clock frequency instead. */
    };
}

static Property riscv_harts_props[] = {
    DEFINE_PROP_UINT32("hartid-base", EspRISCVCPU, hartid_base, 0),
    DEFINE_PROP_BOOL("has-pma", EspRISCVCPU, has_pma, false),
    DEFINE_PROP_BOOL("has-pmp32", EspRISCVCPU, has_pmp32, false),
    DEFINE_PROP_BOOL("clic-ext-irq", EspRISCVCPU, clic_ext_irq, false),
    DEFINE_PROP_UINT8("clic-thresh-pad", EspRISCVCPU, clic_thresh_pad, 0x0f),
    DEFINE_PROP_BOOL("mie-as-bitmap", EspRISCVCPU, mie_as_bitmap, false),
    DEFINE_PROP_END_OF_LIST(),
};


static void esp_cpu_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    CPUClass *cc = CPU_CLASS(klass);
    EspRISCVCPUClass *cpuclass = ESP_CPU_CLASS(klass);

    device_class_set_props(dc, riscv_harts_props);
    /* Save the parent realize function in order to be able to call it later */
    device_class_set_parent_realize(dc, esp_cpu_realize,
                                    &cpuclass->parent_realize);

    /* Override has_work so the CPU can wake from WFI with our custom
     * interrupt mechanism (MIE CSR is repurposed on C6). */
    cpuclass->parent_has_work = cc->has_work;
    cc->has_work = esp_cpu_has_work;
}

static const TypeInfo esp_cpu_info = {
    .name = TYPE_ESP_RISCV_CPU,
    .parent = TYPE_RISCV_CPU_BASE32,
    .instance_size = sizeof(EspRISCVCPU),
    .instance_align = __alignof__(EspRISCVCPU),
    .instance_init = esp_cpu_init,
    .class_size = sizeof(EspRISCVCPUClass),
    .class_init = esp_cpu_class_init,
};

static void esp_cpu_register_type(void)
{
    type_register_static(&esp_cpu_info);
}

type_init(esp_cpu_register_type)
