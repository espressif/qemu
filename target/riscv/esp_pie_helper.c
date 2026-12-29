/*
 * Espressif Hardware Loop (Xesploop) and Processor Instruction Extension
 * (PIE / Xespv2p2) runtime helpers.
 *
 * Designed so the vector state and helpers scale cleanly to future 256-bit
 * PIE versions (e.g. Xespv3p0) via esp_pie_vlen_bytes().
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qemu/bswap.h"
#include "cpu.h"
#include "exec/exec-all.h"
#include "exec/cpu_ldst.h"
#include "exec/helper-proto.h"

#define ESP_EXT_ILL_RSN_HWLP  BIT(1)
#define ESP_EXT_ILL_RSN_PIE   BIT(2)

#define ESP_HWLP_COUNT_MASK   0x00ffffffU
#define ESP_PIE_XACC_MASK     0x000000ffffffffffULL

#define ESP_PIE_CFG_MIS_ST    BIT(0)
#define ESP_PIE_CFG_MIS_LD    BIT(1)
#define ESP_PIE_CFG_VXSAT     BIT(2)
#define ESP_PIE_CFG_RM_EXC    BIT(3)
#define ESP_PIE_CFG_WR_MASK   0x000000f3U

/* Fused memory op codes (must match xespv2p2.decode) */
enum {
    ESP_MEM_NONE = 0,
    ESP_MEM_LD_INCP = 1,
    ESP_MEM_ST_INCP = 2,
    ESP_MEM_LD_IP = 3,
    ESP_MEM_LD_XP = 4,
    ESP_MEM_ST_IP = 5,
    ESP_MEM_ST_XP = 6,
    ESP_MEM_LDBC_INCP = 7,
};

/* =========================================================================
 * Xesploop (Hardware Loop) helpers
 * ========================================================================= */

static void hwlp_check_enabled(CPURISCVState *env, uintptr_t ra)
{
    if ((env->esp_hwlp.state & 0x3) == 0) {
        env->esp_ext_ill_pending = ESP_EXT_ILL_RSN_HWLP;
        riscv_raise_exception(env, RISCV_EXCP_ILLEGAL_INST, ra);
    }
    env->esp_hwlp.state = (env->esp_hwlp.state & ~0x3U) | 0x3U;
}

void helper_esp_hwlp_setup(CPURISCVState *env, uint32_t id,
                           target_ulong pc, target_ulong off,
                           target_ulong count)
{
    hwlp_check_enabled(env, GETPC());
    id &= 1;
    env->esp_hwlp.start[id] = (uint32_t)(pc + 4);
    env->esp_hwlp.end[id] = (uint32_t)(pc + off);
    env->esp_hwlp.count[id] = (uint32_t)count & ESP_HWLP_COUNT_MASK;
}

void helper_esp_hwlp_starti(CPURISCVState *env, uint32_t id,
                            target_ulong pc, target_ulong off)
{
    hwlp_check_enabled(env, GETPC());
    env->esp_hwlp.start[id & 1] = (uint32_t)(pc + off);
}

void helper_esp_hwlp_endi(CPURISCVState *env, uint32_t id,
                          target_ulong pc, target_ulong off)
{
    hwlp_check_enabled(env, GETPC());
    env->esp_hwlp.end[id & 1] = (uint32_t)(pc + off);
}

void helper_esp_hwlp_count(CPURISCVState *env, uint32_t id,
                           target_ulong count)
{
    hwlp_check_enabled(env, GETPC());
    env->esp_hwlp.count[id & 1] = (uint32_t)count & ESP_HWLP_COUNT_MASK;
}

target_ulong helper_esp_hwlp_step(CPURISCVState *env,
                                  target_ulong insn_pc,
                                  target_ulong next_pc)
{
    if ((env->esp_hwlp.state & 0x3) == 0) {
        return next_pc;
    }

    /*
     * Loop 0 (inner) has higher priority than Loop 1 (outer).
     * When both share the same EndAddr and Loop 0 finishes (count 1 -> 0),
     * Loop 1 is also evaluated on the same instruction.
     */
    for (int i = 0; i < 2; i++) {
        if (env->esp_hwlp.count[i] > 0 &&
            env->esp_hwlp.end[i] == (uint32_t)insn_pc) {
            env->esp_hwlp.count[i]--;
            if (env->esp_hwlp.count[i] > 0) {
                return env->esp_hwlp.start[i];
            }
        }
    }
    return next_pc;
}

/* =========================================================================
 * PIE (Xespv) common primitives
 * ========================================================================= */

static inline void pie_check_enabled(CPURISCVState *env, uintptr_t ra)
{
    if ((env->esp_pie.state & 0x3) == 0) {
        env->esp_ext_ill_pending = ESP_EXT_ILL_RSN_PIE;
        riscv_raise_exception(env, RISCV_EXCP_ILLEGAL_INST, ra);
    }
    env->esp_pie.state = 0x3;
}

static inline unsigned pie_vlenb(CPURISCVState *env)
{
    return esp_pie_vlen_bytes(riscv_cpu_cfg(env));
}

static inline void pie_set_vxsat(CPURISCVState *env)
{
    env->esp_pie.cfg |= ESP_PIE_CFG_VXSAT;
}

static inline int64_t pie_clamp_s(CPURISCVState *env, int64_t val,
                                  int64_t lo, int64_t hi)
{
    if (val < lo) {
        pie_set_vxsat(env);
        return lo;
    }
    if (val > hi) {
        pie_set_vxsat(env);
        return hi;
    }
    return val;
}

static inline uint64_t pie_clamp_u(CPURISCVState *env, int64_t val,
                                   uint64_t hi)
{
    if (val < 0) {
        pie_set_vxsat(env);
        return 0;
    }
    if ((uint64_t)val > hi) {
        pie_set_vxsat(env);
        return hi;
    }
    return (uint64_t)val;
}

static inline uint64_t pie_clamp_u64(CPURISCVState *env, uint64_t val,
                                     uint64_t hi)
{
    if (val > hi) {
        pie_set_vxsat(env);
        return hi;
    }
    return val;
}

static int64_t pie_round_rshift_s64(CPURISCVState *env, int64_t val,
                                    unsigned sh, unsigned rm)
{
    unsigned eff_rm = (rm == 7) ? ((env->esp_pie.cfg >> 4) & 7) : rm;
    bool unnecessary = (rm == 7 && eff_rm == 7);

    if (sh == 0) {
        return val;
    }
    if (sh >= 64) {
        if (unnecessary && val != 0) {
            env->esp_pie.cfg |= ESP_PIE_CFG_RM_EXC;
        }
        int64_t q = val < 0 ? -1 : 0;
        switch (eff_rm) {
        case 0: /* rdn / FLOOR */
        case 7:
            return q;
        case 1: /* rup / CEILING */
            return val > 0 ? 1 : 0;
        case 2: /* raz / UP */
            return val > 0 ? 1 : (val < 0 ? -1 : 0);
        default: /* rtz, rhaz, rhtz, rne */
            return 0;
        }
    }

    int64_t q = val >> sh;
    uint64_t rem_mask = (1ULL << sh) - 1;
    uint64_t rem = (uint64_t)val & rem_mask;
    uint64_t half = 1ULL << (sh - 1);

    if (unnecessary) {
        if (rem != 0) {
            env->esp_pie.cfg |= ESP_PIE_CFG_RM_EXC;
        }
        return q;
    }

    switch (eff_rm) {
    case 0: /* rdn: FLOOR */
        return q;
    case 1: /* rup: CEILING */
        return q + (rem != 0);
    case 2: /* raz: UP (away from zero) */
        return (val >= 0) ? (q + (rem != 0)) : q;
    case 3: /* rtz: DOWN (toward zero) */
        return (val >= 0) ? q : (q + (rem != 0));
    case 4: /* rhaz: HALF_UP (ties away from zero) */
        if (rem > half) {
            return q + 1;
        }
        if (rem < half) {
            return q;
        }
        return (val >= 0) ? (q + 1) : q;
    case 5: /* rhtz: HALF_DOWN (ties toward zero) */
        if (rem > half) {
            return q + 1;
        }
        if (rem < half) {
            return q;
        }
        return (val >= 0) ? q : (q + 1);
    case 6: /* rne: HALF_EVEN */
        if (rem > half) {
            return q + 1;
        }
        if (rem < half) {
            return q;
        }
        return q + (q & 1);
    default:
        return q;
    }
}

static uint64_t pie_round_rshift_u64(CPURISCVState *env, uint64_t val,
                                     unsigned sh, unsigned rm)
{
    unsigned eff_rm = (rm == 7) ? ((env->esp_pie.cfg >> 4) & 7) : rm;
    bool unnecessary = (rm == 7 && eff_rm == 7);

    if (sh == 0) {
        return val;
    }
    if (sh >= 64) {
        if (unnecessary && val != 0) {
            env->esp_pie.cfg |= ESP_PIE_CFG_RM_EXC;
        }
        return (eff_rm == 1 || eff_rm == 2) && val != 0 ? 1 : 0;
    }

    uint64_t q = val >> sh;
    uint64_t rem_mask = (1ULL << sh) - 1;
    uint64_t rem = val & rem_mask;
    uint64_t half = 1ULL << (sh - 1);

    if (unnecessary) {
        if (rem != 0) {
            env->esp_pie.cfg |= ESP_PIE_CFG_RM_EXC;
        }
        return q;
    }

    switch (eff_rm) {
    case 0: /* FLOOR */
    case 3: /* DOWN */
        return q;
    case 1: /* CEILING */
    case 2: /* UP */
        return q + (rem != 0);
    case 4: /* HALF_UP */
        return q + (rem >= half);
    case 5: /* HALF_DOWN */
        return q + (rem > half);
    case 6: /* HALF_EVEN */
        if (rem > half) {
            return q + 1;
        }
        if (rem < half) {
            return q;
        }
        return q + (q & 1);
    default:
        return q;
    }
}

static inline uint32_t pie_ld_addr(CPURISCVState *env, uint32_t addr,
                                   unsigned align_bytes)
{
    if (!(env->esp_pie.cfg & ESP_PIE_CFG_MIS_LD)) {
        addr &= ~(align_bytes - 1);
    }
    return addr;
}

static inline uint32_t pie_st_addr(CPURISCVState *env, uint32_t addr,
                                   unsigned align_bytes)
{
    if (!(env->esp_pie.cfg & ESP_PIE_CFG_MIS_ST)) {
        addr &= ~(align_bytes - 1);
    }
    return addr;
}

static void pie_load_bytes(CPURISCVState *env, uint32_t addr,
                           uint8_t *dst, unsigned nbytes, uintptr_t ra)
{
    uint32_t a = pie_ld_addr(env, addr, nbytes);
    if ((a & 3) == 0 && (nbytes & 3) == 0) {
        for (unsigned i = 0; i < nbytes; i += 4) {
            uint32_t w = cpu_ldl_le_data_ra(env, a + i, ra);
            stl_le_p(dst + i, w);
        }
    } else {
        for (unsigned i = 0; i < nbytes; i++) {
            dst[i] = cpu_ldub_data_ra(env, a + i, ra);
        }
    }
}

static void pie_store_bytes(CPURISCVState *env, uint32_t addr,
                            const uint8_t *src, unsigned nbytes, uintptr_t ra)
{
    uint32_t a = pie_st_addr(env, addr, nbytes);
    if ((a & 3) == 0 && (nbytes & 3) == 0) {
        for (unsigned i = 0; i < nbytes; i += 4) {
            uint32_t w = ldl_le_p(src + i);
            cpu_stl_le_data_ra(env, a + i, w, ra);
        }
    } else {
        for (unsigned i = 0; i < nbytes; i++) {
            cpu_stb_data_ra(env, a + i, src[i], ra);
        }
    }
}

static inline void pie_set_gpr(CPURISCVState *env, unsigned reg, uint32_t val)
{
    if (reg != 0) {
        env->gpr[reg] = (target_ulong)(int32_t)val;
    }
}

static inline uint32_t pie_get_gpr(CPURISCVState *env, unsigned reg)
{
    return reg == 0 ? 0 : (uint32_t)env->gpr[reg];
}

static inline void pie_fused_mem_exec(CPURISCVState *env, unsigned mem,
                                      unsigned qu, unsigned rs1, unsigned rs2,
                                      int32_t imm, unsigned ldbc_ew,
                                      uint8_t *ld_buf, bool *do_ld,
                                      uintptr_t ra)
{
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    *do_ld = false;

    switch (mem) {
    case ESP_MEM_NONE:
        return;
    case ESP_MEM_LD_INCP:
        pie_load_bytes(env, addr, ld_buf, vlenb, ra);
        *do_ld = true;
        pie_set_gpr(env, rs1, addr + vlenb);
        return;
    case ESP_MEM_ST_INCP:
        pie_store_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
        pie_set_gpr(env, rs1, addr + vlenb);
        return;
    case ESP_MEM_LD_IP:
        pie_load_bytes(env, addr, ld_buf, vlenb, ra);
        *do_ld = true;
        pie_set_gpr(env, rs1, addr + (uint32_t)imm);
        return;
    case ESP_MEM_LD_XP:
        pie_load_bytes(env, addr, ld_buf, vlenb, ra);
        *do_ld = true;
        pie_set_gpr(env, rs1, addr + pie_get_gpr(env, rs2));
        return;
    case ESP_MEM_ST_IP:
        pie_store_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
        pie_set_gpr(env, rs1, addr + (uint32_t)imm);
        return;
    case ESP_MEM_ST_XP:
        pie_store_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
        pie_set_gpr(env, rs1, addr + pie_get_gpr(env, rs2));
        return;
    case ESP_MEM_LDBC_INCP: {
        unsigned sz = 1U << ldbc_ew;
        uint8_t elem[4];
        pie_load_bytes(env, addr, elem, sz, ra);
        for (unsigned i = 0; i < vlenb; i += sz) {
            memcpy(ld_buf + i, elem, sz);
        }
        *do_ld = true;
        pie_set_gpr(env, rs1, addr + sz);
        return;
    }
    default:
        g_assert_not_reached();
    }
}

/* =========================================================================
 * Scalar RV32 PIE instructions
 * ========================================================================= */

void helper_esp_addsubx(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned rd = extract32(desc, 0, 5);
    unsigned rs1 = extract32(desc, 5, 5);
    unsigned rs2 = extract32(desc, 10, 5);
    unsigned sh = extract32(desc, 15, 2);
    unsigned is_sub = extract32(desc, 17, 1);

    uint32_t a = pie_get_gpr(env, rs1);
    uint32_t b = pie_get_gpr(env, rs2) << sh;
    pie_set_gpr(env, rd, is_sub ? (a - b) : (a + b));
}

void helper_esp_sat(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    /* Verified on S31 silicon: ESP.SAT rs2, rd, rs1 clamps rs2 in-place
     * between min(rd, rs1) and max(rd, rs1). */
    unsigned rd = extract32(desc, 0, 5);
    unsigned rs1 = extract32(desc, 5, 5);
    unsigned rs2 = extract32(desc, 10, 5);

    int32_t val = (int32_t)pie_get_gpr(env, rs2);
    int32_t b0 = (int32_t)pie_get_gpr(env, rd);
    int32_t b1 = (int32_t)pie_get_gpr(env, rs1);
    int32_t lo = MIN(b0, b1);
    int32_t hi = MAX(b0, b1);
    int32_t res = (int32_t)pie_clamp_s(env, val, lo, hi);
    pie_set_gpr(env, rs2, (uint32_t)res);
}

/* =========================================================================
 * Bitwise, Zero, Data Exchange
 * ========================================================================= */

void helper_esp_vbit(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned op = extract32(desc, 9, 2);
    unsigned vlenb = pie_vlenb(env);

    for (unsigned i = 0; i < vlenb; i++) {
        uint8_t a = env->esp_pie.q[qx][i];
        uint8_t b = env->esp_pie.q[qy][i];
        switch (op) {
        case 0:
            env->esp_pie.q[qz][i] = a & b;
            break;
        case 1:
            env->esp_pie.q[qz][i] = a | b;
            break;
        case 2:
            env->esp_pie.q[qz][i] = a ^ b;
            break;
        default:
            env->esp_pie.q[qz][i] = ~a;
            break;
        }
    }
}

void helper_esp_zero(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned kind = extract32(desc, 0, 2);
    unsigned qz = extract32(desc, 2, 3);

    if (kind == 0) {
        memset(env->esp_pie.q[qz], 0, pie_vlenb(env));
    } else if (kind == 1) {
        memset(env->esp_pie.qacc_l, 0, pie_vlenb(env) * 2);
        memset(env->esp_pie.qacc_h, 0, pie_vlenb(env) * 2);
    } else {
        env->esp_pie.xacc = 0;
    }
}

void helper_esp_movx_r(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned rd = extract32(desc, 0, 5);
    unsigned reg = extract32(desc, 5, 4);
    uint32_t val = 0;

    switch (reg) {
    case 0: /* SAR */
        val = env->esp_pie.sar & 0x3f;
        break;
    case 1: /* SAR_BYTES */
        val = env->esp_pie.sar_byte & 0xf;
        break;
    case 2: /* FFT_BIT_WIDTH */
        val = env->esp_pie.fft_bit_width & 0xf;
        break;
    case 3: /* CFG (clears vxsat and rm_exc on read) */
        val = env->esp_pie.cfg;
        env->esp_pie.cfg &= ~(ESP_PIE_CFG_VXSAT | ESP_PIE_CFG_RM_EXC);
        break;
    case 4: /* PERF */
        val = env->esp_pie.perf;
        break;
    case 5: /* XACC.L */
        val = (uint32_t)(env->esp_pie.xacc & 0xffffffffULL);
        break;
    case 6: /* XACC.H */
        val = (uint32_t)((env->esp_pie.xacc >> 32) & 0xffULL);
        break;
    default:
        break;
    }
    pie_set_gpr(env, rd, val);
}

void helper_esp_movx_w(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned rs1 = extract32(desc, 0, 5);
    unsigned reg = extract32(desc, 5, 4);
    uint32_t val = pie_get_gpr(env, rs1);

    switch (reg) {
    case 0: /* SAR */
        env->esp_pie.sar = val & 0x3f;
        break;
    case 1: /* SAR_BYTES */
        env->esp_pie.sar_byte = val & 0xf;
        break;
    case 2: /* FFT_BIT_WIDTH */
        env->esp_pie.fft_bit_width = val & 0xf;
        break;
    case 3: /* CFG */
        env->esp_pie.cfg = val & ESP_PIE_CFG_WR_MASK;
        break;
    case 4: /* PERF */
        env->esp_pie.perf = val;
        break;
    case 5: /* XACC.L */
        env->esp_pie.xacc = (env->esp_pie.xacc & 0xff00000000ULL) |
                            (uint64_t)val;
        break;
    case 6: /* XACC.H */
        env->esp_pie.xacc = (env->esp_pie.xacc & 0x00ffffffffULL) |
                            (((uint64_t)(val & 0xff)) << 32);
        break;
    default:
        break;
    }
}

void helper_esp_movi_a(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qy = extract32(desc, 0, 3);
    unsigned rd = extract32(desc, 3, 5);
    unsigned sel = extract32(desc, 8, 4);
    unsigned ew = extract32(desc, 12, 2);
    uint32_t val = 0;

    switch (ew) {
    case 0:
        val = env->esp_pie.q[qy][sel & 15];
        break;
    case 1:
        val = lduw_le_p(&env->esp_pie.q[qy][(sel & 7) * 2]);
        break;
    default:
        val = ldl_le_p(&env->esp_pie.q[qy][(sel & 3) * 4]);
        break;
    }
    pie_set_gpr(env, rd, val);
}

void helper_esp_movi_q(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qy = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned sel = extract32(desc, 8, 4);
    unsigned ew = extract32(desc, 12, 2);
    uint32_t val = pie_get_gpr(env, rs1);

    switch (ew) {
    case 0:
        env->esp_pie.q[qy][sel & 15] = (uint8_t)val;
        break;
    case 1:
        stw_le_p(&env->esp_pie.q[qy][(sel & 7) * 2], (uint16_t)val);
        break;
    default:
        stl_le_p(&env->esp_pie.q[qy][(sel & 3) * 4], val);
        break;
    }
}

static void pie_extend_to_qacc(CPURISCVState *env, const uint8_t *src,
                               unsigned ew, bool is_signed)
{
    unsigned vlenb = pie_vlenb(env);
    if (ew == 0) {
        unsigned n = vlenb;
        unsigned half = n / 2;
        for (unsigned i = 0; i < n; i++) {
            uint32_t v = is_signed ? (uint32_t)(int32_t)(int8_t)src[i]
                                   : (uint32_t)src[i];
            if (i < half) {
                stl_le_p(&env->esp_pie.qacc_l[i * 4], v);
            } else {
                stl_le_p(&env->esp_pie.qacc_h[(i - half) * 4], v);
            }
        }
    } else {
        unsigned n = vlenb / 2;
        unsigned half = n / 2;
        for (unsigned i = 0; i < n; i++) {
            uint16_t raw = lduw_le_p(&src[i * 2]);
            uint64_t v = is_signed ? (uint64_t)(int64_t)(int16_t)raw
                                   : (uint64_t)raw;
            if (i < half) {
                stq_le_p(&env->esp_pie.qacc_l[i * 8], v);
            } else {
                stq_le_p(&env->esp_pie.qacc_h[(i - half) * 8], v);
            }
        }
    }
}

void helper_esp_mov_qacc(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qu = extract32(desc, 0, 3);
    unsigned ew = extract32(desc, 3, 2);
    bool is_signed = extract32(desc, 5, 1);

    pie_extend_to_qacc(env, env->esp_pie.q[qu], ew, is_signed);
}

static void pie_extend_to_qpair(CPURISCVState *env, const uint8_t *src,
                                unsigned qlo, unsigned qhi,
                                unsigned ew, bool is_signed)
{
    unsigned vlenb = pie_vlenb(env);
    uint8_t lo[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t hi[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        unsigned half = vlenb / 2;
        for (unsigned i = 0; i < half; i++) {
            uint16_t a = is_signed ? (uint16_t)(int16_t)(int8_t)src[i]
                                   : (uint16_t)src[i];
            uint16_t b = is_signed ? (uint16_t)(int16_t)(int8_t)src[half + i]
                                   : (uint16_t)src[half + i];
            stw_le_p(&lo[i * 2], a);
            stw_le_p(&hi[i * 2], b);
        }
    } else {
        unsigned half = vlenb / 4;
        for (unsigned i = 0; i < half; i++) {
            uint16_t ra = lduw_le_p(&src[i * 2]);
            uint16_t rb = lduw_le_p(&src[(half + i) * 2]);
            uint32_t a = is_signed ? (uint32_t)(int32_t)(int16_t)ra : (uint32_t)ra;
            uint32_t b = is_signed ? (uint32_t)(int32_t)(int16_t)rb : (uint32_t)rb;
            stl_le_p(&lo[i * 4], a);
            stl_le_p(&hi[i * 4], b);
        }
    }
    memcpy(env->esp_pie.q[qlo], lo, vlenb);
    memcpy(env->esp_pie.q[qhi], hi, vlenb);
}

void helper_esp_vext(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qv = extract32(desc, 3, 3);
    unsigned qw = extract32(desc, 6, 3);
    unsigned ew = extract32(desc, 9, 2);
    bool is_signed = extract32(desc, 11, 1);

    pie_extend_to_qpair(env, env->esp_pie.q[qw], qz, qv, ew, is_signed);
}

void helper_esp_vzip(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qx = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned ew = extract32(desc, 6, 2);
    bool is_unzip = extract32(desc, 8, 1);
    unsigned vlenb = pie_vlenb(env);
    unsigned esz = 1U << ew;
    unsigned n = vlenb / esz;
    uint8_t out_x[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t out_y[ESP_PIE_MAX_VLEN_BYTES];

    if (!is_unzip) {
        /* VZIP: interleave x[0..n/2-1], y[0..n/2-1] -> out_x; upper -> out_y */
        unsigned half = n / 2;
        for (unsigned i = 0; i < half; i++) {
            memcpy(&out_x[(2 * i) * esz], &env->esp_pie.q[qx][i * esz], esz);
            memcpy(&out_x[(2 * i + 1) * esz], &env->esp_pie.q[qy][i * esz], esz);
            memcpy(&out_y[(2 * i) * esz], &env->esp_pie.q[qx][(half + i) * esz], esz);
            memcpy(&out_y[(2 * i + 1) * esz], &env->esp_pie.q[qy][(half + i) * esz], esz);
        }
    } else {
        /* VUNZIP: even elements -> out_x, odd elements -> out_y */
        unsigned half = n / 2;
        for (unsigned i = 0; i < half; i++) {
            memcpy(&out_x[i * esz], &env->esp_pie.q[qx][(2 * i) * esz], esz);
            memcpy(&out_x[(half + i) * esz], &env->esp_pie.q[qy][(2 * i) * esz], esz);
            memcpy(&out_y[i * esz], &env->esp_pie.q[qx][(2 * i + 1) * esz], esz);
            memcpy(&out_y[(half + i) * esz], &env->esp_pie.q[qy][(2 * i + 1) * esz], esz);
        }
    }
    memcpy(env->esp_pie.q[qx], out_x, vlenb);
    memcpy(env->esp_pie.q[qy], out_y, vlenb);
}

void helper_esp_vzipt(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qx = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qw = extract32(desc, 6, 3);
    unsigned ew = extract32(desc, 9, 2);
    bool is_unzip = extract32(desc, 11, 1);
    unsigned vlenb = pie_vlenb(env);
    unsigned esz = 1U << ew;
    unsigned n = vlenb / esz;
    uint8_t src[3 * ESP_PIE_MAX_VLEN_BYTES];
    uint8_t dst[3 * ESP_PIE_MAX_VLEN_BYTES];

    memcpy(src, env->esp_pie.q[qx], vlenb);
    memcpy(src + vlenb, env->esp_pie.q[qy], vlenb);
    memcpy(src + 2 * vlenb, env->esp_pie.q[qw], vlenb);

    if (!is_unzip) {
        /* Round-robin interleave: dst[3*i + c] = src[c*n + i] */
        for (unsigned i = 0; i < n; i++) {
            for (unsigned c = 0; c < 3; c++) {
                memcpy(&dst[(3 * i + c) * esz], &src[(c * n + i) * esz], esz);
            }
        }
    } else {
        /* Inverse deinterleave: dst[c*n + i] = src[3*i + c] */
        for (unsigned i = 0; i < n; i++) {
            for (unsigned c = 0; c < 3; c++) {
                memcpy(&dst[(c * n + i) * esz], &src[(3 * i + c) * esz], esz);
            }
        }
    }
    memcpy(env->esp_pie.q[qx], dst, vlenb);
    memcpy(env->esp_pie.q[qy], dst + vlenb, vlenb);
    memcpy(env->esp_pie.q[qw], dst + 2 * vlenb, vlenb);
}

/* =========================================================================
 * Vector Addition / Subtraction / Abs / ReLU / PReLU / Comparison / Clamp
 * ========================================================================= */

void helper_esp_vabs(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qv = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned ew = extract32(desc, 6, 2);
    unsigned vlenb = pie_vlenb(env);
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    /* Verified on S31 silicon: INT_MIN wraps (-128 -> -128). */
    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            int8_t v = (int8_t)env->esp_pie.q[qy][i];
            res[i] = (uint8_t)(v < 0 ? (uint8_t)(-(uint8_t)v) : (uint8_t)v);
        }
    } else if (ew == 1) {
        for (unsigned i = 0; i < vlenb; i += 2) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
            uint16_t r = v < 0 ? (uint16_t)(-(uint16_t)v) : (uint16_t)v;
            stw_le_p(&res[i], r);
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 4) {
            int32_t v = (int32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            uint32_t r = v < 0 ? (uint32_t)(-(uint32_t)v) : (uint32_t)v;
            stl_le_p(&res[i], r);
        }
    }
    memcpy(env->esp_pie.q[qv], res, vlenb);
}

static void pie_do_addsub(CPURISCVState *env, const uint8_t *a,
                          const uint8_t *b, uint8_t *out,
                          unsigned ew, bool is_signed, bool is_sub, bool sat)
{
    unsigned vlenb = pie_vlenb(env);
    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            if (is_signed) {
                int64_t r = (int64_t)(int8_t)a[i] +
                            (is_sub ? -(int64_t)(int8_t)b[i] : (int64_t)(int8_t)b[i]);
                out[i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, r, INT8_MIN, INT8_MAX)
                             : (uint8_t)r;
            } else {
                int64_t r = (int64_t)a[i] + (is_sub ? -(int64_t)b[i] : (int64_t)b[i]);
                out[i] = sat ? (uint8_t)pie_clamp_u(env, r, UINT8_MAX) : (uint8_t)r;
            }
        }
    } else if (ew == 1) {
        for (unsigned i = 0; i < vlenb; i += 2) {
            if (is_signed) {
                int64_t va = (int16_t)lduw_le_p(&a[i]);
                int64_t vb = (int16_t)lduw_le_p(&b[i]);
                int64_t r = is_sub ? (va - vb) : (va + vb);
                uint16_t v = sat ? (uint16_t)(int16_t)pie_clamp_s(env, r, INT16_MIN, INT16_MAX)
                                 : (uint16_t)r;
                stw_le_p(&out[i], v);
            } else {
                int64_t va = lduw_le_p(&a[i]);
                int64_t vb = lduw_le_p(&b[i]);
                int64_t r = is_sub ? (va - vb) : (va + vb);
                uint16_t v = sat ? (uint16_t)pie_clamp_u(env, r, UINT16_MAX) : (uint16_t)r;
                stw_le_p(&out[i], v);
            }
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 4) {
            if (is_signed) {
                int64_t va = (int32_t)ldl_le_p(&a[i]);
                int64_t vb = (int32_t)ldl_le_p(&b[i]);
                int64_t r = is_sub ? (va - vb) : (va + vb);
                uint32_t v = sat ? (uint32_t)(int32_t)pie_clamp_s(env, r, INT32_MIN, INT32_MAX)
                                 : (uint32_t)r;
                stl_le_p(&out[i], v);
            } else {
                int64_t va = (uint32_t)ldl_le_p(&a[i]);
                int64_t vb = (uint32_t)ldl_le_p(&b[i]);
                int64_t r = is_sub ? (va - vb) : (va + vb);
                uint32_t v = sat ? (uint32_t)pie_clamp_u(env, r, UINT32_MAX) : (uint32_t)r;
                stl_le_p(&out[i], v);
            }
        }
    }
}

void helper_esp_vaddsub(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qv = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned qu = extract32(desc, 9, 3);
    unsigned rs1 = extract32(desc, 12, 5);
    unsigned ew = extract32(desc, 17, 2);
    bool is_signed = extract32(desc, 19, 1);
    bool is_sub = extract32(desc, 20, 1);
    bool sat = extract32(desc, 21, 1);
    unsigned mem = extract32(desc, 22, 3);

    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;

    pie_do_addsub(env, env->esp_pie.q[qx], env->esp_pie.q[qy], res,
                  ew, is_signed, is_sub, sat);
    pie_fused_mem_exec(env, mem, qu, rs1, 0, 0, 0, ld_buf, &do_ld, ra);

    memcpy(env->esp_pie.q[qv], res, pie_vlenb(env));
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, pie_vlenb(env));
    }
}

void helper_esp_vsaddsub(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qv = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned ew = extract32(desc, 11, 2);
    bool is_signed = extract32(desc, 13, 1);
    bool is_sub = extract32(desc, 14, 1);
    bool sat = extract32(desc, 15, 1);

    uint32_t sc = pie_get_gpr(env, rs1);
    uint8_t b[ESP_PIE_MAX_VLEN_BYTES];
    unsigned vlenb = pie_vlenb(env);
    if (ew == 0) {
        memset(b, sc & 0xff, vlenb);
    } else {
        for (unsigned i = 0; i < vlenb; i += 2) {
            stw_le_p(&b[i], (uint16_t)sc);
        }
    }
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];
    pie_do_addsub(env, env->esp_pie.q[qx], b, res, ew, is_signed, is_sub, sat);
    memcpy(env->esp_pie.q[qv], res, vlenb);
}

void helper_esp_vminmax(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned qu = extract32(desc, 9, 3);
    unsigned rs1 = extract32(desc, 12, 5);
    unsigned ew = extract32(desc, 17, 2);
    bool is_signed = extract32(desc, 19, 1);
    bool is_min = extract32(desc, 20, 1);
    unsigned mem = extract32(desc, 21, 3);
    unsigned vlenb = pie_vlenb(env);

    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;
    const uint8_t *a = env->esp_pie.q[qx];
    const uint8_t *b = env->esp_pie.q[qy];

    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            if (is_signed) {
                int8_t va = (int8_t)a[i], vb = (int8_t)b[i];
                res[i] = (uint8_t)(is_min ? MIN(va, vb) : MAX(va, vb));
            } else {
                res[i] = is_min ? MIN(a[i], b[i]) : MAX(a[i], b[i]);
            }
        }
    } else if (ew == 1) {
        for (unsigned i = 0; i < vlenb; i += 2) {
            if (is_signed) {
                int16_t va = (int16_t)lduw_le_p(&a[i]);
                int16_t vb = (int16_t)lduw_le_p(&b[i]);
                stw_le_p(&res[i], (uint16_t)(is_min ? MIN(va, vb) : MAX(va, vb)));
            } else {
                uint16_t va = lduw_le_p(&a[i]);
                uint16_t vb = lduw_le_p(&b[i]);
                stw_le_p(&res[i], is_min ? MIN(va, vb) : MAX(va, vb));
            }
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 4) {
            if (is_signed) {
                int32_t va = (int32_t)ldl_le_p(&a[i]);
                int32_t vb = (int32_t)ldl_le_p(&b[i]);
                stl_le_p(&res[i], (uint32_t)(is_min ? MIN(va, vb) : MAX(va, vb)));
            } else {
                uint32_t va = ldl_le_p(&a[i]);
                uint32_t vb = ldl_le_p(&b[i]);
                stl_le_p(&res[i], is_min ? MIN(va, vb) : MAX(va, vb));
            }
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, 0, 0, 0, ld_buf, &do_ld, ra);
    memcpy(env->esp_pie.q[qz], res, vlenb);
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

void helper_esp_vminmax_a(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qw = extract32(desc, 0, 3);
    unsigned rd = extract32(desc, 3, 5);
    unsigned ew = extract32(desc, 8, 2);
    bool is_signed = extract32(desc, 10, 1);
    bool is_min = extract32(desc, 11, 1);
    unsigned vlenb = pie_vlenb(env);
    const uint8_t *a = env->esp_pie.q[qw];
    uint32_t out = 0;

    if (ew == 0) {
        if (is_signed) {
            int8_t best = (int8_t)a[0];
            for (unsigned i = 1; i < vlenb; i++) {
                int8_t v = (int8_t)a[i];
                best = is_min ? MIN(best, v) : MAX(best, v);
            }
            out = (uint32_t)(int32_t)best;
        } else {
            uint8_t best = a[0];
            for (unsigned i = 1; i < vlenb; i++) {
                best = is_min ? MIN(best, a[i]) : MAX(best, a[i]);
            }
            out = best;
        }
    } else if (ew == 1) {
        if (is_signed) {
            int16_t best = (int16_t)lduw_le_p(&a[0]);
            for (unsigned i = 2; i < vlenb; i += 2) {
                int16_t v = (int16_t)lduw_le_p(&a[i]);
                best = is_min ? MIN(best, v) : MAX(best, v);
            }
            out = (uint32_t)(int32_t)best;
        } else {
            uint16_t best = lduw_le_p(&a[0]);
            for (unsigned i = 2; i < vlenb; i += 2) {
                uint16_t v = lduw_le_p(&a[i]);
                best = is_min ? MIN(best, v) : MAX(best, v);
            }
            out = best;
        }
    } else {
        if (is_signed) {
            int32_t best = (int32_t)ldl_le_p(&a[0]);
            for (unsigned i = 4; i < vlenb; i += 4) {
                int32_t v = (int32_t)ldl_le_p(&a[i]);
                best = is_min ? MIN(best, v) : MAX(best, v);
            }
            out = (uint32_t)best;
        } else {
            uint32_t best = ldl_le_p(&a[0]);
            for (unsigned i = 4; i < vlenb; i += 4) {
                uint32_t v = ldl_le_p(&a[i]);
                best = is_min ? MIN(best, v) : MAX(best, v);
            }
            out = best;
        }
    }
    pie_set_gpr(env, rd, out);
}

void helper_esp_vcmp(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned ew = extract32(desc, 9, 2);
    bool is_signed = extract32(desc, 11, 1);
    unsigned cmp_op = extract32(desc, 12, 2); /* 0=EQ, 1=LT, 2=GT */
    unsigned vlenb = pie_vlenb(env);
    const uint8_t *a = env->esp_pie.q[qx];
    const uint8_t *b = env->esp_pie.q[qy];
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            bool cond;
            if (is_signed) {
                int8_t va = (int8_t)a[i], vb = (int8_t)b[i];
                cond = (cmp_op == 0) ? (va == vb) : (cmp_op == 1 ? (va < vb) : (va > vb));
            } else {
                cond = (cmp_op == 0) ? (a[i] == b[i]) : (cmp_op == 1 ? (a[i] < b[i]) : (a[i] > b[i]));
            }
            res[i] = cond ? 0xff : 0x00;
        }
    } else if (ew == 1) {
        for (unsigned i = 0; i < vlenb; i += 2) {
            bool cond;
            if (is_signed) {
                int16_t va = (int16_t)lduw_le_p(&a[i]);
                int16_t vb = (int16_t)lduw_le_p(&b[i]);
                cond = (cmp_op == 0) ? (va == vb) : (cmp_op == 1 ? (va < vb) : (va > vb));
            } else {
                uint16_t va = lduw_le_p(&a[i]);
                uint16_t vb = lduw_le_p(&b[i]);
                cond = (cmp_op == 0) ? (va == vb) : (cmp_op == 1 ? (va < vb) : (va > vb));
            }
            stw_le_p(&res[i], cond ? 0xffff : 0x0000);
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 4) {
            bool cond;
            if (is_signed) {
                int32_t va = (int32_t)ldl_le_p(&a[i]);
                int32_t vb = (int32_t)ldl_le_p(&b[i]);
                cond = (cmp_op == 0) ? (va == vb) : (cmp_op == 1 ? (va < vb) : (va > vb));
            } else {
                uint32_t va = ldl_le_p(&a[i]);
                uint32_t vb = ldl_le_p(&b[i]);
                cond = (cmp_op == 0) ? (va == vb) : (cmp_op == 1 ? (va < vb) : (va > vb));
            }
            stl_le_p(&res[i], cond ? 0xffffffffU : 0x00000000U);
        }
    }
    memcpy(env->esp_pie.q[qz], res, vlenb);
}

void helper_esp_vclamp_s16(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned sel = extract32(desc, 6, 4);
    unsigned vlenb = pie_vlenb(env);
    int32_t lo = -(1 << sel);
    int32_t hi = (1 << sel) - 1;
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    for (unsigned i = 0; i < vlenb; i += 2) {
        int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qx][i]);
        int16_t c = (int16_t)pie_clamp_s(env, v, lo, hi);
        stw_le_p(&res[i], (uint16_t)c);
    }
    memcpy(env->esp_pie.q[qz], res, vlenb);
}

void helper_esp_vsat(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned rs2 = extract32(desc, 11, 5);
    unsigned ew = extract32(desc, 16, 2);
    bool is_signed = extract32(desc, 18, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t r1 = pie_get_gpr(env, rs1);
    uint32_t r2 = pie_get_gpr(env, rs2);
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        if (is_signed) {
            int8_t b0 = (int8_t)r1, b1 = (int8_t)r2;
            int8_t lo = MIN(b0, b1), hi = MAX(b0, b1);
            for (unsigned i = 0; i < vlenb; i++) {
                int8_t v = (int8_t)env->esp_pie.q[qx][i];
                res[i] = (uint8_t)(int8_t)pie_clamp_s(env, v, lo, hi);
            }
        } else {
            uint8_t b0 = (uint8_t)r1, b1 = (uint8_t)r2;
            uint8_t lo = MIN(b0, b1), hi = MAX(b0, b1);
            for (unsigned i = 0; i < vlenb; i++) {
                uint8_t v = env->esp_pie.q[qx][i];
                if (v < lo) { pie_set_vxsat(env); v = lo; }
                else if (v > hi) { pie_set_vxsat(env); v = hi; }
                res[i] = v;
            }
        }
    } else if (ew == 1) {
        if (is_signed) {
            int16_t b0 = (int16_t)r1, b1 = (int16_t)r2;
            int16_t lo = MIN(b0, b1), hi = MAX(b0, b1);
            for (unsigned i = 0; i < vlenb; i += 2) {
                int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qx][i]);
                stw_le_p(&res[i], (uint16_t)(int16_t)pie_clamp_s(env, v, lo, hi));
            }
        } else {
            uint16_t b0 = (uint16_t)r1, b1 = (uint16_t)r2;
            uint16_t lo = MIN(b0, b1), hi = MAX(b0, b1);
            for (unsigned i = 0; i < vlenb; i += 2) {
                uint16_t v = lduw_le_p(&env->esp_pie.q[qx][i]);
                if (v < lo) { pie_set_vxsat(env); v = lo; }
                else if (v > hi) { pie_set_vxsat(env); v = hi; }
                stw_le_p(&res[i], v);
            }
        }
    } else {
        if (is_signed) {
            int32_t b0 = (int32_t)r1, b1 = (int32_t)r2;
            int32_t lo = MIN(b0, b1), hi = MAX(b0, b1);
            for (unsigned i = 0; i < vlenb; i += 4) {
                int32_t v = (int32_t)ldl_le_p(&env->esp_pie.q[qx][i]);
                stl_le_p(&res[i], (uint32_t)(int32_t)pie_clamp_s(env, v, lo, hi));
            }
        } else {
            uint32_t lo = MIN(r1, r2), hi = MAX(r1, r2);
            for (unsigned i = 0; i < vlenb; i += 4) {
                uint32_t v = ldl_le_p(&env->esp_pie.q[qx][i]);
                if (v < lo) { pie_set_vxsat(env); v = lo; }
                else if (v > hi) { pie_set_vxsat(env); v = hi; }
                stl_le_p(&res[i], v);
            }
        }
    }
    memcpy(env->esp_pie.q[qz], res, vlenb);
}

void helper_esp_vrelu(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qy = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned rs2 = extract32(desc, 8, 5);
    unsigned ew = extract32(desc, 13, 2);
    bool sat = extract32(desc, 15, 1);
    unsigned rm = extract32(desc, 16, 3);
    unsigned vlenb = pie_vlenb(env);
    uint32_t r1 = pie_get_gpr(env, rs1);
    uint32_t r2 = pie_get_gpr(env, rs2);

    if (ew == 0) {
        unsigned sh = r1 & 0x1f;
        int64_t mult = (int8_t)r2;
        for (unsigned i = 0; i < vlenb; i++) {
            int8_t v = (int8_t)env->esp_pie.q[qy][i];
            if (v <= 0) {
                int64_t r = pie_round_rshift_s64(env, (int64_t)v * mult, sh, rm);
                env->esp_pie.q[qy][i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, r, INT8_MIN, INT8_MAX)
                                            : (uint8_t)r;
            }
        }
    } else {
        unsigned sh = r1 & 0x3f;
        int64_t mult = (int16_t)r2;
        for (unsigned i = 0; i < vlenb; i += 2) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
            if (v <= 0) {
                int64_t r = pie_round_rshift_s64(env, (int64_t)v * mult, sh, rm);
                uint16_t o = sat ? (uint16_t)(int16_t)pie_clamp_s(env, r, INT16_MIN, INT16_MAX)
                                 : (uint16_t)r;
                stw_le_p(&env->esp_pie.q[qy][i], o);
            }
        }
    }
}

void helper_esp_vprelu(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qx = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned ew = extract32(desc, 14, 2);
    bool sat = extract32(desc, 16, 1);
    unsigned rm = extract32(desc, 17, 3);
    unsigned vlenb = pie_vlenb(env);
    uint32_t r1 = pie_get_gpr(env, rs1);
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        unsigned sh = r1 & 0x1f;
        for (unsigned i = 0; i < vlenb; i++) {
            int8_t vx = (int8_t)env->esp_pie.q[qx][i];
            int8_t vy = (int8_t)env->esp_pie.q[qy][i];
            if (vx <= 0) {
                int64_t r = pie_round_rshift_s64(env, (int64_t)vx * vy, sh, rm);
                res[i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, r, INT8_MIN, INT8_MAX)
                             : (uint8_t)r;
            } else {
                res[i] = (uint8_t)vx;
            }
        }
    } else {
        unsigned sh = r1 & 0x3f;
        for (unsigned i = 0; i < vlenb; i += 2) {
            int16_t vx = (int16_t)lduw_le_p(&env->esp_pie.q[qx][i]);
            int16_t vy = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
            uint16_t o;
            if (vx <= 0) {
                int64_t r = pie_round_rshift_s64(env, (int64_t)vx * vy, sh, rm);
                o = sat ? (uint16_t)(int16_t)pie_clamp_s(env, r, INT16_MIN, INT16_MAX)
                        : (uint16_t)r;
            } else {
                o = (uint16_t)vx;
            }
            stw_le_p(&res[i], o);
        }
    }
    memcpy(env->esp_pie.q[qz], res, vlenb);
}

/* =========================================================================
 * Vector Multiply & Complex Multiply
 * ========================================================================= */

void helper_esp_vmul(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned qu = extract32(desc, 9, 3);
    unsigned rs1 = extract32(desc, 12, 5);
    unsigned ew = extract32(desc, 17, 2);
    bool is_signed = extract32(desc, 19, 1);
    bool sat = extract32(desc, 20, 1);
    unsigned rm = extract32(desc, 21, 3);
    unsigned mem = extract32(desc, 24, 3);
    unsigned vlenb = pie_vlenb(env);
    unsigned sh = (ew == 0 && is_signed) ? (env->esp_pie.sar & 0x1f)
                                         : (env->esp_pie.sar & 0x3f);

    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;

    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            if (is_signed) {
                int64_t p = (int64_t)(int8_t)env->esp_pie.q[qx][i] *
                            (int64_t)(int8_t)env->esp_pie.q[qy][i];
                int64_t r = pie_round_rshift_s64(env, p, sh, rm);
                res[i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, r, INT8_MIN, INT8_MAX)
                             : (uint8_t)r;
            } else {
                uint64_t p = (uint64_t)env->esp_pie.q[qx][i] *
                             (uint64_t)env->esp_pie.q[qy][i];
                uint64_t r = pie_round_rshift_u64(env, p, sh, rm);
                res[i] = sat ? (uint8_t)pie_clamp_u64(env, r, UINT8_MAX)
                             : (uint8_t)r;
            }
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 2) {
            if (is_signed) {
                int64_t p = (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][i]) *
                            (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
                int64_t r = pie_round_rshift_s64(env, p, sh, rm);
                uint16_t v = sat ? (uint16_t)(int16_t)pie_clamp_s(env, r, INT16_MIN, INT16_MAX)
                                 : (uint16_t)r;
                stw_le_p(&res[i], v);
            } else {
                uint64_t p = (uint64_t)lduw_le_p(&env->esp_pie.q[qx][i]) *
                             (uint64_t)lduw_le_p(&env->esp_pie.q[qy][i]);
                uint64_t r = pie_round_rshift_u64(env, p, sh, rm);
                uint16_t v = sat ? (uint16_t)pie_clamp_u64(env, r, UINT16_MAX)
                                 : (uint16_t)r;
                stw_le_p(&res[i], v);
            }
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, 0, 0, 0, ld_buf, &do_ld, ra);
    memcpy(env->esp_pie.q[qz], res, vlenb);
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

void helper_esp_vmul_wide(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qv = extract32(desc, 3, 3);
    unsigned qx = extract32(desc, 6, 3);
    unsigned qy = extract32(desc, 9, 3);
    unsigned ew = extract32(desc, 12, 2);
    unsigned rm = extract32(desc, 14, 3);
    unsigned vlenb = pie_vlenb(env);
    unsigned sh = env->esp_pie.sar & 0x3f;
    uint8_t lo[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t hi[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        /* VMUL.S16.S8XS8 */
        unsigned half = vlenb / 2;
        for (unsigned i = 0; i < half; i++) {
            int64_t p0 = (int64_t)(int8_t)env->esp_pie.q[qx][i] *
                         (int64_t)(int8_t)env->esp_pie.q[qy][i];
            int64_t p1 = (int64_t)(int8_t)env->esp_pie.q[qx][half + i] *
                         (int64_t)(int8_t)env->esp_pie.q[qy][half + i];
            stw_le_p(&lo[i * 2], (uint16_t)pie_round_rshift_s64(env, p0, sh, rm));
            stw_le_p(&hi[i * 2], (uint16_t)pie_round_rshift_s64(env, p1, sh, rm));
        }
    } else {
        /* VMUL.S32.S16XS16 */
        unsigned half = vlenb / 4;
        for (unsigned i = 0; i < half; i++) {
            int64_t p0 = (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]) *
                         (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
            int64_t p1 = (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][(half + i) * 2]) *
                         (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qy][(half + i) * 2]);
            stl_le_p(&lo[i * 4], (uint32_t)pie_round_rshift_s64(env, p0, sh, rm));
            stl_le_p(&hi[i * 4], (uint32_t)pie_round_rshift_s64(env, p1, sh, rm));
        }
    }
    memcpy(env->esp_pie.q[qz], lo, vlenb);
    memcpy(env->esp_pie.q[qv], hi, vlenb);
}

void helper_esp_cmul(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned qu = extract32(desc, 9, 3);
    unsigned rs1 = extract32(desc, 12, 5);
    unsigned ew = extract32(desc, 17, 2);
    bool is_signed = extract32(desc, 19, 1);
    bool sat = extract32(desc, 20, 1);
    unsigned rm = extract32(desc, 21, 3);
    unsigned sel = extract32(desc, 24, 2);
    unsigned mem = extract32(desc, 26, 3);
    unsigned vlenb = pie_vlenb(env);
    unsigned half_bytes = vlenb / 2;
    unsigned base = (sel & 1) ? half_bytes : 0;
    bool conj = (sel & 2) != 0;
    unsigned sh = (ew == 0) ? (env->esp_pie.sar & 0x1f)
                            : (env->esp_pie.sar & 0x3f);

    /* Preserves the unselected half of qz (verified on S31 silicon). */
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;
    memcpy(res, env->esp_pie.q[qz], vlenb);

    if (ew == 0) {
        for (unsigned off = base; off < base + half_bytes; off += 2) {
            int64_t xr, xi, yr, yi;
            if (is_signed) {
                xr = (int8_t)env->esp_pie.q[qx][off];
                xi = (int8_t)env->esp_pie.q[qx][off + 1];
                yr = (int8_t)env->esp_pie.q[qy][off];
                yi = (int8_t)env->esp_pie.q[qy][off + 1];
            } else {
                xr = env->esp_pie.q[qx][off];
                xi = env->esp_pie.q[qx][off + 1];
                yr = env->esp_pie.q[qy][off];
                yi = env->esp_pie.q[qy][off + 1];
            }
            int64_t re = conj ? (xr * yr + xi * yi) : (xr * yr - xi * yi);
            int64_t im = conj ? (xr * yi - xi * yr) : (xr * yi + xi * yr);
            int64_t rre = pie_round_rshift_s64(env, re, sh, rm);
            int64_t rim = pie_round_rshift_s64(env, im, sh, rm);
            if (is_signed) {
                res[off] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, rre, INT8_MIN, INT8_MAX)
                               : (uint8_t)rre;
                res[off + 1] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, rim, INT8_MIN, INT8_MAX)
                                   : (uint8_t)rim;
            } else {
                res[off] = sat ? (uint8_t)pie_clamp_u(env, rre, UINT8_MAX) : (uint8_t)rre;
                res[off + 1] = sat ? (uint8_t)pie_clamp_u(env, rim, UINT8_MAX) : (uint8_t)rim;
            }
        }
    } else {
        for (unsigned off = base; off < base + half_bytes; off += 4) {
            int64_t xr, xi, yr, yi;
            if (is_signed) {
                xr = (int16_t)lduw_le_p(&env->esp_pie.q[qx][off]);
                xi = (int16_t)lduw_le_p(&env->esp_pie.q[qx][off + 2]);
                yr = (int16_t)lduw_le_p(&env->esp_pie.q[qy][off]);
                yi = (int16_t)lduw_le_p(&env->esp_pie.q[qy][off + 2]);
            } else {
                xr = lduw_le_p(&env->esp_pie.q[qx][off]);
                xi = lduw_le_p(&env->esp_pie.q[qx][off + 2]);
                yr = lduw_le_p(&env->esp_pie.q[qy][off]);
                yi = lduw_le_p(&env->esp_pie.q[qy][off + 2]);
            }
            int64_t re = conj ? (xr * yr + xi * yi) : (xr * yr - xi * yi);
            int64_t im = conj ? (xr * yi - xi * yr) : (xr * yi + xi * yr);
            int64_t rre = pie_round_rshift_s64(env, re, sh, rm);
            int64_t rim = pie_round_rshift_s64(env, im, sh, rm);
            if (is_signed) {
                stw_le_p(&res[off], sat ? (uint16_t)(int16_t)pie_clamp_s(env, rre, INT16_MIN, INT16_MAX)
                                        : (uint16_t)rre);
                stw_le_p(&res[off + 2], sat ? (uint16_t)(int16_t)pie_clamp_s(env, rim, INT16_MIN, INT16_MAX)
                                            : (uint16_t)rim);
            } else {
                stw_le_p(&res[off], sat ? (uint16_t)pie_clamp_u(env, rre, UINT16_MAX)
                                        : (uint16_t)rre);
                stw_le_p(&res[off + 2], sat ? (uint16_t)pie_clamp_u(env, rim, UINT16_MAX)
                                            : (uint16_t)rim);
            }
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, 0, 0, 0, ld_buf, &do_ld, ra);
    memcpy(env->esp_pie.q[qz], res, vlenb);
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

/* =========================================================================
 * Multiply-Accumulate (VMULAS, VCMULAS, VSMULAS)
 * ========================================================================= */

static inline int64_t pie_add_sat_s64(CPURISCVState *env, int64_t a, int64_t b,
                                      bool sat)
{
    __int128 sum = (__int128)a + (__int128)b;
    if (sat) {
        if (sum > INT64_MAX) {
            pie_set_vxsat(env);
            return INT64_MAX;
        }
        if (sum < INT64_MIN) {
            pie_set_vxsat(env);
            return INT64_MIN;
        }
    }
    return (int64_t)sum;
}

static inline uint64_t pie_add_sat_u64(CPURISCVState *env, uint64_t a,
                                       uint64_t b, bool sat)
{
    unsigned __int128 sum = (unsigned __int128)a + (unsigned __int128)b;
    if (sat && sum > UINT64_MAX) {
        pie_set_vxsat(env);
        return UINT64_MAX;
    }
    return (uint64_t)sum;
}

void helper_esp_vmulas(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qx = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qu = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned rs2 = extract32(desc, 14, 5);
    unsigned ew = extract32(desc, 19, 2);
    bool is_signed = extract32(desc, 21, 1);
    bool is_xacc = extract32(desc, 22, 1);
    bool sat = extract32(desc, 23, 1);
    unsigned mem = extract32(desc, 24, 3);
    unsigned vlenb = pie_vlenb(env);

    uint8_t new_ql[ESP_PIE_MAX_VLEN_BYTES * 2];
    uint8_t new_qh[ESP_PIE_MAX_VLEN_BYTES * 2];
    int64_t new_xacc = env->esp_pie.xacc;
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;

    if (is_xacc) {
        int64_t sum = 0;
        if (ew == 0) {
            for (unsigned i = 0; i < vlenb; i++) {
                if (is_signed) {
                    sum += (int64_t)(int8_t)env->esp_pie.q[qx][i] *
                           (int64_t)(int8_t)env->esp_pie.q[qy][i];
                } else {
                    sum += (int64_t)env->esp_pie.q[qx][i] *
                           (int64_t)env->esp_pie.q[qy][i];
                }
            }
        } else {
            for (unsigned i = 0; i < vlenb; i += 2) {
                if (is_signed) {
                    sum += (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][i]) *
                           (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
                } else {
                    sum += (int64_t)lduw_le_p(&env->esp_pie.q[qx][i]) *
                           (int64_t)lduw_le_p(&env->esp_pie.q[qy][i]);
                }
            }
        }
        if (is_signed) {
            int64_t acc = sextract64(env->esp_pie.xacc, 0, 40) + sum;
            if (sat) {
                acc = pie_clamp_s(env, acc, -(1LL << 39), (1LL << 39) - 1);
            }
            new_xacc = acc & ESP_PIE_XACC_MASK;
        } else {
            uint64_t acc = (env->esp_pie.xacc & ESP_PIE_XACC_MASK) + (uint64_t)sum;
            if (sat) {
                acc = pie_clamp_u64(env, acc, ESP_PIE_XACC_MASK);
            }
            new_xacc = acc & ESP_PIE_XACC_MASK;
        }
    } else {
        /* QACC */
        if (ew == 0) {
            unsigned half = vlenb / 2;
            for (unsigned i = 0; i < vlenb; i++) {
                uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 4]
                                           : &env->esp_pie.qacc_h[(i - half) * 4];
                uint8_t *dst = (i < half) ? &new_ql[i * 4]
                                          : &new_qh[(i - half) * 4];
                if (is_signed) {
                    int64_t p = (int64_t)(int8_t)env->esp_pie.q[qx][i] *
                                (int64_t)(int8_t)env->esp_pie.q[qy][i];
                    int64_t s = (int64_t)(int32_t)ldl_le_p(slot) + p;
                    uint32_t v = sat ? (uint32_t)(int32_t)pie_clamp_s(env, s, INT32_MIN, INT32_MAX)
                                     : (uint32_t)s;
                    stl_le_p(dst, v);
                } else {
                    uint64_t p = (uint64_t)env->esp_pie.q[qx][i] *
                                 (uint64_t)env->esp_pie.q[qy][i];
                    uint64_t s = (uint64_t)(uint32_t)ldl_le_p(slot) + p;
                    uint32_t v = sat ? (uint32_t)pie_clamp_u64(env, s, UINT32_MAX)
                                     : (uint32_t)s;
                    stl_le_p(dst, v);
                }
            }
        } else {
            unsigned n = vlenb / 2;
            unsigned half = n / 2;
            for (unsigned i = 0; i < n; i++) {
                uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 8]
                                           : &env->esp_pie.qacc_h[(i - half) * 8];
                uint8_t *dst = (i < half) ? &new_ql[i * 8]
                                          : &new_qh[(i - half) * 8];
                if (is_signed) {
                    int64_t p = (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]) *
                                (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
                    int64_t v = pie_add_sat_s64(env, (int64_t)ldq_le_p(slot), p, sat);
                    stq_le_p(dst, (uint64_t)v);
                } else {
                    uint64_t p = (uint64_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]) *
                                 (uint64_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
                    uint64_t v = pie_add_sat_u64(env, ldq_le_p(slot), p, sat);
                    stq_le_p(dst, v);
                }
            }
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, rs2, imm, ew, ld_buf, &do_ld, ra);

    if (is_xacc) {
        env->esp_pie.xacc = new_xacc;
    } else {
        memcpy(env->esp_pie.qacc_l, new_ql, vlenb * 2);
        memcpy(env->esp_pie.qacc_h, new_qh, vlenb * 2);
    }
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

void helper_esp_vcmulas(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qx = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qu = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned rs2 = extract32(desc, 14, 5);
    unsigned ew = extract32(desc, 19, 2);
    bool is_hi = extract32(desc, 21, 1);
    bool sat = extract32(desc, 22, 1);
    unsigned mem = extract32(desc, 23, 3);
    unsigned vlenb = pie_vlenb(env);
    unsigned half_bytes = vlenb / 2;
    unsigned base = is_hi ? half_bytes : 0;
    uint8_t *acc_ptr = is_hi ? env->esp_pie.qacc_h : env->esp_pie.qacc_l;
    uint8_t new_acc[ESP_PIE_MAX_VLEN_BYTES * 2];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;

    /* Verified on S31 silicon: standard complex multiply (ac - bd, bc + ad) */
    if (ew == 0) {
        unsigned pairs = half_bytes / 2;
        for (unsigned k = 0; k < pairs; k++) {
            int64_t xr = (int8_t)env->esp_pie.q[qx][base + 2 * k];
            int64_t xi = (int8_t)env->esp_pie.q[qx][base + 2 * k + 1];
            int64_t yr = (int8_t)env->esp_pie.q[qy][base + 2 * k];
            int64_t yi = (int8_t)env->esp_pie.q[qy][base + 2 * k + 1];
            int64_t s0 = (int64_t)(int32_t)ldl_le_p(&acc_ptr[(2 * k) * 4]) +
                         (xr * yr - xi * yi);
            int64_t s1 = (int64_t)(int32_t)ldl_le_p(&acc_ptr[(2 * k + 1) * 4]) +
                         (xi * yr + xr * yi);
            stl_le_p(&new_acc[(2 * k) * 4],
                     sat ? (uint32_t)(int32_t)pie_clamp_s(env, s0, INT32_MIN, INT32_MAX)
                         : (uint32_t)s0);
            stl_le_p(&new_acc[(2 * k + 1) * 4],
                     sat ? (uint32_t)(int32_t)pie_clamp_s(env, s1, INT32_MIN, INT32_MAX)
                         : (uint32_t)s1);
        }
    } else {
        unsigned pairs = half_bytes / 4;
        for (unsigned k = 0; k < pairs; k++) {
            int64_t xr = (int16_t)lduw_le_p(&env->esp_pie.q[qx][base + 4 * k]);
            int64_t xi = (int16_t)lduw_le_p(&env->esp_pie.q[qx][base + 4 * k + 2]);
            int64_t yr = (int16_t)lduw_le_p(&env->esp_pie.q[qy][base + 4 * k]);
            int64_t yi = (int16_t)lduw_le_p(&env->esp_pie.q[qy][base + 4 * k + 2]);
            int64_t v0 = pie_add_sat_s64(env, (int64_t)ldq_le_p(&acc_ptr[(2 * k) * 8]),
                                         xr * yr - xi * yi, sat);
            int64_t v1 = pie_add_sat_s64(env, (int64_t)ldq_le_p(&acc_ptr[(2 * k + 1) * 8]),
                                         xi * yr + xr * yi, sat);
            stq_le_p(&new_acc[(2 * k) * 8], (uint64_t)v0);
            stq_le_p(&new_acc[(2 * k + 1) * 8], (uint64_t)v1);
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, rs2, imm, 0, ld_buf, &do_ld, ra);
    memcpy(acc_ptr, new_acc, vlenb * 2);
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

void helper_esp_vsmulas(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qx = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qu = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned sel = extract32(desc, 14, 4);
    unsigned ew = extract32(desc, 18, 2);
    bool is_signed = extract32(desc, 20, 1);
    bool sat = extract32(desc, 21, 1);
    unsigned mem = extract32(desc, 22, 3);
    unsigned vlenb = pie_vlenb(env);

    uint8_t new_ql[ESP_PIE_MAX_VLEN_BYTES * 2];
    uint8_t new_qh[ESP_PIE_MAX_VLEN_BYTES * 2];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    bool do_ld = false;

    if (ew == 0) {
        unsigned half = vlenb / 2;
        uint8_t raw_sc = env->esp_pie.q[qy][sel & (vlenb - 1)];
        for (unsigned i = 0; i < vlenb; i++) {
            uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 4]
                                       : &env->esp_pie.qacc_h[(i - half) * 4];
            uint8_t *dst = (i < half) ? &new_ql[i * 4]
                                      : &new_qh[(i - half) * 4];
            if (is_signed) {
                int64_t p = (int64_t)(int8_t)env->esp_pie.q[qx][i] *
                            (int64_t)(int8_t)raw_sc;
                int64_t s = (int64_t)(int32_t)ldl_le_p(slot) + p;
                stl_le_p(dst, sat ? (uint32_t)(int32_t)pie_clamp_s(env, s, INT32_MIN, INT32_MAX)
                                  : (uint32_t)s);
            } else {
                uint64_t p = (uint64_t)env->esp_pie.q[qx][i] * (uint64_t)raw_sc;
                uint64_t s = (uint64_t)(uint32_t)ldl_le_p(slot) + p;
                stl_le_p(dst, sat ? (uint32_t)pie_clamp_u64(env, s, UINT32_MAX)
                                  : (uint32_t)s);
            }
        }
    } else {
        unsigned n = vlenb / 2;
        unsigned half = n / 2;
        uint16_t raw_sc = lduw_le_p(&env->esp_pie.q[qy][(sel & (n - 1)) * 2]);
        for (unsigned i = 0; i < n; i++) {
            uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 8]
                                       : &env->esp_pie.qacc_h[(i - half) * 8];
            uint8_t *dst = (i < half) ? &new_ql[i * 8]
                                      : &new_qh[(i - half) * 8];
            if (is_signed) {
                int64_t p = (int64_t)(int16_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]) *
                            (int64_t)(int16_t)raw_sc;
                int64_t v = pie_add_sat_s64(env, (int64_t)ldq_le_p(slot), p, sat);
                stq_le_p(dst, (uint64_t)v);
            } else {
                uint64_t p = (uint64_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]) *
                             (uint64_t)raw_sc;
                uint64_t v = pie_add_sat_u64(env, ldq_le_p(slot), p, sat);
                stq_le_p(dst, v);
            }
        }
    }

    pie_fused_mem_exec(env, mem, qu, rs1, 0, 0, 0, ld_buf, &do_ld, ra);
    memcpy(env->esp_pie.qacc_l, new_ql, vlenb * 2);
    memcpy(env->esp_pie.qacc_h, new_qh, vlenb * 2);
    if (do_ld) {
        memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    }
}

/* =========================================================================
 * Accumulator Readout (SRCMB, SRS) & Shift instructions
 * ========================================================================= */

void helper_esp_srcmb(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qu = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned ew = extract32(desc, 11, 2);
    bool is_signed = extract32(desc, 13, 1);
    bool is_vec = extract32(desc, 14, 1);
    bool sat = extract32(desc, 15, 1);
    unsigned rm = extract32(desc, 16, 3);
    unsigned vlenb = pie_vlenb(env);
    uint8_t out[ESP_PIE_MAX_VLEN_BYTES];
    uint32_t sc_sh = pie_get_gpr(env, rs1);

    if (ew == 0) {
        unsigned half = vlenb / 2;
        for (unsigned i = 0; i < vlenb; i++) {
            uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 4]
                                       : &env->esp_pie.qacc_h[(i - half) * 4];
            unsigned sh = is_vec ? MIN(env->esp_pie.q[qw][i], 0x1fU)
                                 : (sc_sh & 0x1fU);
            if (is_signed) {
                int64_t shifted = pie_round_rshift_s64(env, (int32_t)ldl_le_p(slot), sh, rm);
                stl_le_p(slot, (uint32_t)shifted);
                out[i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, shifted, INT8_MIN, INT8_MAX)
                             : (uint8_t)shifted;
            } else {
                uint64_t shifted = pie_round_rshift_u64(env, (uint32_t)ldl_le_p(slot), sh, rm);
                stl_le_p(slot, (uint32_t)shifted);
                out[i] = sat ? (uint8_t)pie_clamp_u64(env, shifted, UINT8_MAX)
                             : (uint8_t)shifted;
            }
        }
    } else {
        unsigned n = vlenb / 2;
        unsigned half = n / 2;
        for (unsigned i = 0; i < n; i++) {
            uint8_t *slot = (i < half) ? &env->esp_pie.qacc_l[i * 8]
                                       : &env->esp_pie.qacc_h[(i - half) * 8];
            unsigned sh;
            if (is_vec) {
                uint16_t v = lduw_le_p(&env->esp_pie.q[qw][i * 2]);
                sh = MIN(v, 0x3fU);
            } else {
                sh = sc_sh & 0x3fU;
            }
            if (is_signed) {
                int64_t shifted = pie_round_rshift_s64(env, (int64_t)ldq_le_p(slot), sh, rm);
                stq_le_p(slot, (uint64_t)shifted);
                uint16_t r = sat ? (uint16_t)(int16_t)pie_clamp_s(env, shifted, INT16_MIN, INT16_MAX)
                                 : (uint16_t)shifted;
                stw_le_p(&out[i * 2], r);
            } else {
                uint64_t shifted = pie_round_rshift_u64(env, ldq_le_p(slot), sh, rm);
                stq_le_p(slot, shifted);
                uint16_t r = sat ? (uint16_t)pie_clamp_u64(env, shifted, UINT16_MAX)
                                 : (uint16_t)shifted;
                stw_le_p(&out[i * 2], r);
            }
        }
    }
    memcpy(env->esp_pie.q[qu], out, vlenb);
}

void helper_esp_srs_xacc(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned rd = extract32(desc, 0, 5);
    unsigned rs1 = extract32(desc, 5, 5);
    bool is_signed = extract32(desc, 10, 1);
    bool sat = extract32(desc, 11, 1);
    unsigned rm = extract32(desc, 12, 3);
    unsigned sh = pie_get_gpr(env, rs1) & 0x3f;
    uint32_t out;

    if (is_signed) {
        int64_t v = sextract64(env->esp_pie.xacc, 0, 40);
        int64_t shifted = pie_round_rshift_s64(env, v, sh, rm);
        env->esp_pie.xacc = shifted & ESP_PIE_XACC_MASK;
        out = sat ? (uint32_t)(int32_t)pie_clamp_s(env, shifted, INT32_MIN, INT32_MAX)
                  : (uint32_t)shifted;
    } else {
        uint64_t v = env->esp_pie.xacc & ESP_PIE_XACC_MASK;
        uint64_t shifted = pie_round_rshift_u64(env, v, sh, rm);
        env->esp_pie.xacc = shifted & ESP_PIE_XACC_MASK;
        out = sat ? (uint32_t)pie_clamp_u64(env, shifted, UINT32_MAX)
                  : (uint32_t)shifted;
    }
    pie_set_gpr(env, rd, out);
}

void helper_esp_vsl_32(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qu = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    bool is_signed = extract32(desc, 6, 1);
    bool sat = extract32(desc, 7, 1);
    unsigned vlenb = pie_vlenb(env);
    unsigned sh = env->esp_pie.sar & 0x3f;
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    for (unsigned i = 0; i < vlenb; i += 4) {
        if (is_signed) {
            int64_t v = (int32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            uint32_t o;
            if (sat) {
                if (sh >= 32) {
                    if (v > 0) {
                        pie_set_vxsat(env);
                        o = INT32_MAX;
                    } else if (v < 0) {
                        pie_set_vxsat(env);
                        o = (uint32_t)INT32_MIN;
                    } else {
                        o = 0;
                    }
                } else {
                    int64_t shifted = v << sh;
                    o = (uint32_t)(int32_t)pie_clamp_s(env, shifted, INT32_MIN, INT32_MAX);
                }
            } else {
                o = (sh >= 32) ? 0 : ((uint32_t)v << sh);
            }
            stl_le_p(&res[i], o);
        } else {
            uint64_t v = (uint32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            uint32_t o;
            if (sat) {
                if (sh >= 32) {
                    if (v != 0) {
                        pie_set_vxsat(env);
                        o = UINT32_MAX;
                    } else {
                        o = 0;
                    }
                } else {
                    o = (uint32_t)pie_clamp_u64(env, v << sh, UINT32_MAX);
                }
            } else {
                o = (sh >= 32) ? 0 : ((uint32_t)v << sh);
            }
            stl_le_p(&res[i], o);
        }
    }
    memcpy(env->esp_pie.q[qu], res, vlenb);
}

void helper_esp_vsr_32(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qu = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    bool is_signed = extract32(desc, 6, 1);
    unsigned rm = extract32(desc, 7, 3);
    unsigned vlenb = pie_vlenb(env);
    unsigned sh = env->esp_pie.sar & 0x3f;
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    for (unsigned i = 0; i < vlenb; i += 4) {
        uint32_t o;
        if (is_signed) {
            int64_t v = (int32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            o = (uint32_t)pie_round_rshift_s64(env, v, sh, rm);
        } else {
            uint64_t v = (uint32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            o = (uint32_t)pie_round_rshift_u64(env, v, sh, rm);
        }
        stl_le_p(&res[i], o);
    }
    memcpy(env->esp_pie.q[qu], res, vlenb);
}

void helper_esp_vshiftd(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qu = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qw = extract32(desc, 6, 3);
    unsigned ew = extract32(desc, 9, 2);
    bool is_right = extract32(desc, 11, 1);
    bool sat = extract32(desc, 12, 1);
    unsigned rm = extract32(desc, 13, 3);
    unsigned vlenb = pie_vlenb(env);
    uint8_t res[ESP_PIE_MAX_VLEN_BYTES];

    if (ew == 0) {
        for (unsigned i = 0; i < vlenb; i++) {
            int64_t v = (int8_t)env->esp_pie.q[qy][i];
            int32_t s = sextract32(env->esp_pie.q[qw][i], 0, 4);
            if (is_right) {
                s = -s;
            }
            int64_t r = (s >= 0) ? (v << s)
                                 : pie_round_rshift_s64(env, v, (unsigned)(-s), rm);
            res[i] = sat ? (uint8_t)(int8_t)pie_clamp_s(env, r, INT8_MIN, INT8_MAX)
                         : (uint8_t)r;
        }
    } else if (ew == 1) {
        for (unsigned i = 0; i < vlenb; i += 2) {
            int64_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i]);
            int32_t s = sextract32(lduw_le_p(&env->esp_pie.q[qw][i]), 0, 5);
            if (is_right) {
                s = -s;
            }
            int64_t r = (s >= 0) ? (v << s)
                                 : pie_round_rshift_s64(env, v, (unsigned)(-s), rm);
            uint16_t o = sat ? (uint16_t)(int16_t)pie_clamp_s(env, r, INT16_MIN, INT16_MAX)
                             : (uint16_t)r;
            stw_le_p(&res[i], o);
        }
    } else {
        for (unsigned i = 0; i < vlenb; i += 4) {
            int64_t v = (int32_t)ldl_le_p(&env->esp_pie.q[qy][i]);
            int32_t s = sextract32(ldl_le_p(&env->esp_pie.q[qw][i]), 0, 6);
            if (is_right) {
                s = -s;
            }
            int64_t r;
            if (s >= 0) {
                if (s >= 32) {
                    r = (v > 0) ? ((int64_t)INT32_MAX + 1)
                                : (v < 0 ? ((int64_t)INT32_MIN - 1) : 0);
                } else {
                    r = v << s;
                }
            } else {
                r = pie_round_rshift_s64(env, v, (unsigned)(-s), rm);
            }
            uint32_t o = sat ? (uint32_t)(int32_t)pie_clamp_s(env, r, INT32_MIN, INT32_MAX)
                             : ((s >= 32) ? 0 : (uint32_t)r);
            stl_le_p(&res[i], o);
        }
    }
    memcpy(env->esp_pie.q[qu], res, vlenb);
}

static void pie_shift_2q(CPURISCVState *env, unsigned qy, unsigned qw,
                         unsigned nbytes, bool is_right)
{
    unsigned vlenb = pie_vlenb(env);
    uint8_t cat[ESP_PIE_MAX_VLEN_BYTES * 2];
    uint8_t out[ESP_PIE_MAX_VLEN_BYTES * 2];

    /* {qy, qw} in little-endian: qw is low bytes [0..vlenb-1], qy is high [vlenb..2*vlenb-1] */
    memcpy(cat, env->esp_pie.q[qw], vlenb);
    memcpy(cat + vlenb, env->esp_pie.q[qy], vlenb);
    memset(out, 0, sizeof(out));

    if (!is_right) {
        if (nbytes < 2 * vlenb) {
            memcpy(out + nbytes, cat, 2 * vlenb - nbytes);
        }
    } else {
        if (nbytes < 2 * vlenb) {
            memcpy(out, cat + nbytes, 2 * vlenb - nbytes);
        }
    }
    memcpy(env->esp_pie.q[qw], out, vlenb);
    memcpy(env->esp_pie.q[qy], out + vlenb, vlenb);
}

void helper_esp_slrci_2q(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qy = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned sel = extract32(desc, 6, 4);
    bool is_right = extract32(desc, 10, 1);

    pie_shift_2q(env, qy, qw, sel + 1, is_right);
}

void helper_esp_slrcxxp_2q(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qy = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned rs2 = extract32(desc, 11, 5);
    bool is_right = extract32(desc, 16, 1);

    uint32_t r1 = pie_get_gpr(env, rs1);
    uint32_t r2 = pie_get_gpr(env, rs2);
    pie_shift_2q(env, qy, qw, (r1 & 0xf) + 1, is_right);
    pie_set_gpr(env, rs1, r1 + r2);
}

static void pie_src_extract(CPURISCVState *env, const uint8_t *hi,
                            const uint8_t *lo, uint8_t *out)
{
    unsigned vlenb = pie_vlenb(env);
    unsigned sh = env->esp_pie.sar_byte & (vlenb - 1);
    uint8_t cat[ESP_PIE_MAX_VLEN_BYTES * 2];

    memcpy(cat, lo, vlenb);
    memcpy(cat + vlenb, hi, vlenb);
    memcpy(out, cat + sh, vlenb);
}

void helper_esp_src_q(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    bool qup = extract32(desc, 9, 1);
    unsigned vlenb = pie_vlenb(env);
    uint8_t out[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t qy_copy[ESP_PIE_MAX_VLEN_BYTES];

    memcpy(qy_copy, env->esp_pie.q[qy], vlenb);
    pie_src_extract(env, qy_copy, env->esp_pie.q[qw], out);
    memcpy(env->esp_pie.q[qz], out, vlenb);
    if (qup) {
        memcpy(env->esp_pie.q[qw], qy_copy, vlenb);
    }
}

void helper_esp_src_q_ld(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned rs2 = extract32(desc, 14, 5);
    bool is_xp = extract32(desc, 19, 1);
    unsigned vlenb = pie_vlenb(env);

    uint8_t out[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t ld_buf[ESP_PIE_MAX_VLEN_BYTES];
    uint32_t addr = pie_get_gpr(env, rs1);

    pie_src_extract(env, env->esp_pie.q[qy], env->esp_pie.q[qw], out);
    pie_load_bytes(env, addr, ld_buf, vlenb, ra);

    memcpy(env->esp_pie.q[qw], out, vlenb);
    memcpy(env->esp_pie.q[qu], ld_buf, vlenb);
    pie_set_gpr(env, rs1, addr + (is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm));
}

void helper_esp_srcq_st_incp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qw = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned vlenb = pie_vlenb(env);
    uint8_t out[ESP_PIE_MAX_VLEN_BYTES];
    uint32_t addr = pie_get_gpr(env, rs1);

    pie_src_extract(env, env->esp_pie.q[qy], env->esp_pie.q[qw], out);
    pie_store_bytes(env, addr, out, vlenb, ra);
    pie_set_gpr(env, rs1, addr + vlenb);
}

/* =========================================================================
 * Load / Store instructions
 * ========================================================================= */

void helper_esp_vldst(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned rs2 = extract32(desc, 8, 5);
    bool is_st = extract32(desc, 13, 1);
    unsigned kind = extract32(desc, 14, 2); /* 0=128, 1=L.64, 2=H.64 */
    bool is_xp = extract32(desc, 16, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm;

    if (!is_st) {
        if (kind == 0) {
            pie_load_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
        } else if (kind == 1) {
            pie_load_bytes(env, addr, env->esp_pie.q[qu], 8, ra);
        } else {
            pie_load_bytes(env, addr, env->esp_pie.q[qu] + 8, 8, ra);
        }
    } else {
        if (kind == 0) {
            pie_store_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
        } else if (kind == 1) {
            pie_store_bytes(env, addr, env->esp_pie.q[qu], 8, ra);
        } else {
            pie_store_bytes(env, addr, env->esp_pie.q[qu] + 8, 8, ra);
        }
    }
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_ld_usar(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned rs2 = extract32(desc, 8, 5);
    bool is_xp = extract32(desc, 13, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm;

    pie_load_bytes(env, addr, env->esp_pie.q[qu], vlenb, ra);
    env->esp_pie.sar_byte = addr & (vlenb - 1);
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_vldbc(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned rs2 = extract32(desc, 8, 5);
    unsigned ew = extract32(desc, 13, 2);
    bool is_xp = extract32(desc, 15, 1);
    unsigned vlenb = pie_vlenb(env);
    unsigned sz = 1U << ew;
    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm;
    uint8_t elem[4];

    pie_load_bytes(env, addr, elem, sz, ra);
    for (unsigned i = 0; i < vlenb; i += sz) {
        memcpy(env->esp_pie.q[qu] + i, elem, sz);
    }
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_vldhbc_16_incp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qz = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint8_t raw[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t lo[ESP_PIE_MAX_VLEN_BYTES];
    uint8_t hi[ESP_PIE_MAX_VLEN_BYTES];

    pie_load_bytes(env, addr, raw, vlenb, ra);
    unsigned half = vlenb / 4; /* 4 halfwords per half in 128b */
    for (unsigned i = 0; i < half; i++) {
        uint16_t a = lduw_le_p(&raw[i * 2]);
        uint16_t b = lduw_le_p(&raw[(half + i) * 2]);
        stw_le_p(&lo[i * 4], a);
        stw_le_p(&lo[i * 4 + 2], a);
        stw_le_p(&hi[i * 4], b);
        stw_le_p(&hi[i * 4 + 2], b);
    }
    memcpy(env->esp_pie.q[qu], lo, vlenb);
    memcpy(env->esp_pie.q[qz], hi, vlenb);
    pie_set_gpr(env, rs1, addr + vlenb);
}

void helper_esp_vldext(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qz = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned rs2 = extract32(desc, 11, 5);
    unsigned ew = extract32(desc, 16, 2);
    bool is_signed = extract32(desc, 18, 1);
    bool is_xp = extract32(desc, 19, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm;
    uint8_t raw[ESP_PIE_MAX_VLEN_BYTES];

    pie_load_bytes(env, addr, raw, vlenb, ra);
    pie_extend_to_qpair(env, raw, qu, qz, ew, is_signed);
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_ldqa(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned rs1 = extract32(desc, 0, 5);
    unsigned rs2 = extract32(desc, 5, 5);
    unsigned ew = extract32(desc, 10, 2);
    bool is_signed = extract32(desc, 12, 1);
    bool is_xp = extract32(desc, 13, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = is_xp ? pie_get_gpr(env, rs2) : (uint32_t)imm;
    uint8_t raw[ESP_PIE_MAX_VLEN_BYTES];

    pie_load_bytes(env, addr, raw, vlenb, ra);
    pie_extend_to_qacc(env, raw, ew, is_signed);
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_qacc_ldst(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned rs1 = extract32(desc, 0, 5);
    bool is_st = extract32(desc, 5, 1);
    unsigned qtr = extract32(desc, 6, 2); /* 0=L.L, 1=L.H, 2=H.L, 3=H.H */
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint8_t *ptr = (qtr & 2) ? env->esp_pie.qacc_h : env->esp_pie.qacc_l;
    if (qtr & 1) {
        ptr += vlenb;
    }

    if (!is_st) {
        pie_load_bytes(env, addr, ptr, vlenb, ra);
    } else {
        pie_store_bytes(env, addr, ptr, vlenb, ra);
    }
    pie_set_gpr(env, rs1, addr + (uint32_t)imm);
}

void helper_esp_ua_state_ldst(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned rs1 = extract32(desc, 0, 5);
    bool is_st = extract32(desc, 5, 1);
    unsigned vlenb = pie_vlenb(env);
    uint32_t addr = pie_get_gpr(env, rs1);

    if (!is_st) {
        pie_load_bytes(env, addr, env->esp_pie.ua_state, vlenb, ra);
    } else {
        pie_store_bytes(env, addr, env->esp_pie.ua_state, vlenb, ra);
    }
    pie_set_gpr(env, rs1, addr + (uint32_t)imm);
}

void helper_esp_xacc_ldst(CPURISCVState *env, uint32_t desc, int32_t imm)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned rs1 = extract32(desc, 0, 5);
    bool is_st = extract32(desc, 5, 1);
    bool is_signed = extract32(desc, 6, 1);
    uint32_t addr = pie_get_gpr(env, rs1);
    uint8_t buf[8];

    if (!is_st) {
        pie_load_bytes(env, addr, buf, 8, ra);
        env->esp_pie.xacc = ldq_le_p(buf) & ESP_PIE_XACC_MASK;
    } else {
        uint64_t val = is_signed ? (uint64_t)sextract64(env->esp_pie.xacc, 0, 40)
                                 : (env->esp_pie.xacc & ESP_PIE_XACC_MASK);
        stq_le_p(buf, val);
        pie_store_bytes(env, addr, buf, 8, ra);
    }
    pie_set_gpr(env, rs1, addr + (uint32_t)imm);
}

void helper_esp_ldstxq_32(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qw = extract32(desc, 3, 3);
    unsigned rs1 = extract32(desc, 6, 5);
    unsigned sel4 = extract32(desc, 11, 2);
    unsigned sel8 = extract32(desc, 13, 3);
    bool is_st = extract32(desc, 16, 1);

    uint32_t idx = lduw_le_p(&env->esp_pie.q[qw][sel8 * 2]);
    uint32_t addr = pie_get_gpr(env, rs1) + (idx << 2);
    if (!is_st) {
        pie_load_bytes(env, addr, &env->esp_pie.q[qu][sel4 * 4], 4, ra);
    } else {
        pie_store_bytes(env, addr, &env->esp_pie.q[qu][sel4 * 4], 4, ra);
    }
}

/* =========================================================================
 * FFT instructions
 * ========================================================================= */

static void pie_fft_ams_core(CPURISCVState *env,
                             unsigned qx, unsigned qw, unsigned qy,
                             unsigned lane_byte, unsigned sel2, bool sat,
                             int16_t *out_add0, int16_t *out_add1,
                             int16_t *out_sub0, int16_t *out_sub1)
{
    int64_t xr = (int16_t)lduw_le_p(&env->esp_pie.q[qx][lane_byte]);
    int64_t xi = (int16_t)lduw_le_p(&env->esp_pie.q[qx][lane_byte + 2]);
    int64_t wr = (int16_t)lduw_le_p(&env->esp_pie.q[qw][lane_byte]);
    int64_t wi = (int16_t)lduw_le_p(&env->esp_pie.q[qw][lane_byte + 2]);
    int64_t yr = (int16_t)lduw_le_p(&env->esp_pie.q[qy][lane_byte]);
    int64_t yi = (int16_t)lduw_le_p(&env->esp_pie.q[qy][lane_byte + 2]);
    unsigned sh = env->esp_pie.sar & 0x3f;

    int64_t t0 = xr + wr;
    int64_t t1 = xi - wi;
    int64_t d0 = xr - wr;
    int64_t s1 = xi + wi;
    int64_t p2, p3;
    if (sel2 == 0) {
        p2 = d0 * yr - s1 * yi;
        p3 = d0 * yi + s1 * yr;
    } else {
        p2 = s1 * yi + d0 * yr;
        p3 = s1 * yr - d0 * yi;
    }
    int64_t t2 = pie_round_rshift_s64(env, p2, sh, 7);
    int64_t t3 = pie_round_rshift_s64(env, p3, sh, 7);

    int64_t a0 = t0 + t2;
    int64_t a1 = t1 + t3;
    int64_t b0 = t0 - t2;
    int64_t b1 = t3 - t1;
    if (sat) {
        *out_add0 = (int16_t)pie_clamp_s(env, a0, INT16_MIN, INT16_MAX);
        *out_add1 = (int16_t)pie_clamp_s(env, a1, INT16_MIN, INT16_MAX);
        *out_sub0 = (int16_t)pie_clamp_s(env, b0, INT16_MIN, INT16_MAX);
        *out_sub1 = (int16_t)pie_clamp_s(env, b1, INT16_MIN, INT16_MAX);
    } else {
        *out_add0 = (int16_t)a0;
        *out_add1 = (int16_t)a1;
        *out_sub0 = (int16_t)b0;
        *out_sub1 = (int16_t)b1;
    }
}

void helper_esp_fft_ams_ld(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qz = extract32(desc, 3, 3);
    unsigned qv = extract32(desc, 6, 3);
    unsigned qx = extract32(desc, 9, 3);
    unsigned qw = extract32(desc, 12, 3);
    unsigned qy = extract32(desc, 15, 3);
    unsigned rs1 = extract32(desc, 18, 5);
    unsigned sel = extract32(desc, 23, 1);
    bool sat = extract32(desc, 24, 1);
    unsigned mode = extract32(desc, 25, 2); /* 0=LD.INCP, 1=UAUP, 2=R32.DECP */
    unsigned vlenb = pie_vlenb(env);

    /* Lane positions per TRM: mode 1 (UAUP)=[31:0], mode 0=[63:32], mode 2=[95:64] */
    unsigned src_off = (mode == 1) ? 0 : (mode == 0 ? 4 : 8);
    unsigned dst_off = (mode == 2) ? 8 : 0;

    int16_t a0, a1, b0, b1;
    pie_fft_ams_core(env, qx, qw, qy, src_off, sel, sat, &a0, &a1, &b0, &b1);

    uint32_t addr = pie_get_gpr(env, rs1);
    uint8_t raw[ESP_PIE_MAX_VLEN_BYTES];
    pie_load_bytes(env, addr, raw, vlenb, ra);

    stw_le_p(&env->esp_pie.q[qz][dst_off], (uint16_t)a0);
    stw_le_p(&env->esp_pie.q[qz][dst_off + 2], (uint16_t)a1);
    stw_le_p(&env->esp_pie.q[qv][dst_off], (uint16_t)b0);
    stw_le_p(&env->esp_pie.q[qv][dst_off + 2], (uint16_t)b1);

    if (mode == 0) {
        memcpy(env->esp_pie.q[qu], raw, vlenb);
        pie_set_gpr(env, rs1, addr + vlenb);
    } else if (mode == 1) {
        uint8_t out[ESP_PIE_MAX_VLEN_BYTES];
        pie_src_extract(env, raw, env->esp_pie.ua_state, out);
        memcpy(env->esp_pie.q[qu], out, vlenb);
        memcpy(env->esp_pie.ua_state, raw, vlenb);
        pie_set_gpr(env, rs1, addr + vlenb);
    } else {
        /* Word-reversed order: raw[127:96] -> qu[31:0], ... */
        for (unsigned w = 0; w < vlenb / 4; w++) {
            uint32_t word = ldl_le_p(&raw[(vlenb / 4 - 1 - w) * 4]);
            stl_le_p(&env->esp_pie.q[qu][w * 4], word);
        }
        pie_set_gpr(env, rs1, addr - vlenb);
    }
}

void helper_esp_fft_ams_st_incp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qz = extract32(desc, 3, 3);
    unsigned qx = extract32(desc, 6, 3);
    unsigned qw = extract32(desc, 9, 3);
    unsigned qy = extract32(desc, 12, 3);
    unsigned rs1 = extract32(desc, 15, 5);
    unsigned rs2 = extract32(desc, 20, 5);
    unsigned sel = extract32(desc, 25, 1);
    bool sat = extract32(desc, 26, 1);

    int16_t a0, a1, b0, b1;
    pie_fft_ams_core(env, qx, qw, qy, 12, sel, sat, &a0, &a1, &b0, &b1);

    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t r2 = pie_get_gpr(env, rs2);
    uint8_t st_buf[16];
    if (sel == 0) {
        stw_le_p(&st_buf[0], (uint16_t)((int16_t)(r2 & 0xffff) >> 1));
        stw_le_p(&st_buf[2], (uint16_t)((int16_t)(r2 >> 16) >> 1));
        for (unsigned i = 0; i < 6; i++) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qu][i * 2]);
            stw_le_p(&st_buf[4 + i * 2], (uint16_t)(v >> 1));
        }
    } else {
        stl_le_p(&st_buf[0], r2);
        memcpy(&st_buf[4], env->esp_pie.q[qu], 12);
    }
    pie_store_bytes(env, addr, st_buf, 16, ra);

    stw_le_p(&env->esp_pie.q[qz][12], (uint16_t)b0);
    stw_le_p(&env->esp_pie.q[qz][14], (uint16_t)b1);
    pie_set_gpr(env, rs2, ((uint32_t)(uint16_t)a1 << 16) | (uint16_t)a0);
    pie_set_gpr(env, rs1, addr + 16);
}

void helper_esp_fft_bitrev(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qv = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned bw = env->esp_pie.fft_bit_width & 0xf;
    uint32_t base = pie_get_gpr(env, rs1);
    uint8_t res[16];

    memset(res, 0, sizeof(res));
    if (bw >= 3 && bw <= 10) {
        uint16_t mask = (1U << bw) - 1;
        for (unsigned i = 0; i < 8; i++) {
            uint16_t x = (uint16_t)(base + i) & mask;
            uint16_t rev = 0;
            for (unsigned b = 0; b < bw; b++) {
                if (x & (1U << b)) {
                    rev |= 1U << (bw - 1 - b);
                }
            }
            stw_le_p(&res[i * 2], MAX(x, rev));
        }
    }
    memcpy(env->esp_pie.q[qv], res, 16);
    pie_set_gpr(env, rs1, base + 8);
}

void helper_esp_fft_cmul_ld_xp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qz = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned qx = extract32(desc, 9, 3);
    unsigned rs1 = extract32(desc, 12, 5);
    unsigned rs2 = extract32(desc, 17, 5);
    unsigned sel8 = extract32(desc, 22, 3);
    bool sat = extract32(desc, 25, 1);
    unsigned sh = env->esp_pie.sar & 0x3f;

    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = pie_get_gpr(env, rs2);
    uint8_t ld_buf[16];
    pie_load_bytes(env, addr, ld_buf, 16, ra);

    if (sel8 <= 5) {
        unsigned off = (sel8 / 2) * 4;
        bool normal = (sel8 & 1) != 0;
        int64_t yr = (int16_t)lduw_le_p(&env->esp_pie.q[qy][off]);
        int64_t yi = (int16_t)lduw_le_p(&env->esp_pie.q[qy][off + 2]);
        int64_t xr = (int16_t)lduw_le_p(&env->esp_pie.q[qx][off]);
        int64_t xi = (int16_t)lduw_le_p(&env->esp_pie.q[qx][off + 2]);
        int64_t re = normal ? (yr * xr - yi * xi) : (yr * xr + yi * xi);
        int64_t im = normal ? (yi * xr + yr * xi) : (yi * xr - yr * xi);
        int64_t rre = pie_round_rshift_s64(env, re, sh, 7);
        int64_t rim = pie_round_rshift_s64(env, im, sh, 7);
        stw_le_p(&env->esp_pie.q[qz][off],
                 sat ? (uint16_t)(int16_t)pie_clamp_s(env, rre, INT16_MIN, INT16_MAX)
                     : (uint16_t)rre);
        stw_le_p(&env->esp_pie.q[qz][off + 2],
                 sat ? (uint16_t)(int16_t)pie_clamp_s(env, rim, INT16_MIN, INT16_MAX)
                     : (uint16_t)rim);
    }

    memcpy(env->esp_pie.q[qu], ld_buf, 16);
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_fft_cmul_st_xp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned qy = extract32(desc, 3, 3);
    unsigned qx = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned rs2 = extract32(desc, 14, 5);
    unsigned sel8 = extract32(desc, 19, 3);
    unsigned upd = extract32(desc, 22, 2);
    unsigned sel4 = extract32(desc, 24, 2);
    bool sat = extract32(desc, 26, 1);
    unsigned sh = env->esp_pie.sar & 0x3f;

    int64_t yr = (int16_t)lduw_le_p(&env->esp_pie.q[qy][12]);
    int64_t yi = (int16_t)lduw_le_p(&env->esp_pie.q[qy][14]);
    int64_t xr = (int16_t)lduw_le_p(&env->esp_pie.q[qx][12]);
    int64_t xi = (int16_t)lduw_le_p(&env->esp_pie.q[qx][14]);
    bool normal = (sel8 & 1) != 0;
    int64_t re = normal ? (yr * xr - yi * xi) : (yr * xr + yi * xi);
    int64_t im = normal ? (yi * xr + yr * xi) : (yi * xr - yr * xi);
    int64_t rre = pie_round_rshift_s64(env, re, sh, 7);
    int64_t rim = pie_round_rshift_s64(env, im, sh, 7);
    uint16_t t_re = sat ? (uint16_t)(int16_t)pie_clamp_s(env, rre, INT16_MIN, INT16_MAX)
                        : (uint16_t)rre;
    uint16_t t_im = sat ? (uint16_t)(int16_t)pie_clamp_s(env, rim, INT16_MIN, INT16_MAX)
                        : (uint16_t)rim;

    uint8_t st_buf[16];
    memset(st_buf, 0, sizeof(st_buf));
    if (upd == 0) {
        memcpy(&st_buf[0], env->esp_pie.q[qu], 12);
        stw_le_p(&st_buf[12], t_re);
        stw_le_p(&st_buf[14], t_im);
    } else if (upd == 1) {
        for (unsigned i = 0; i < 4; i++) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
            stw_le_p(&st_buf[i * 2], (uint16_t)(v >> sel4));
        }
        memcpy(&st_buf[8], &env->esp_pie.q[qu][8], 4);
        stw_le_p(&st_buf[12], t_re);
        stw_le_p(&st_buf[14], t_im);
    } else {
        for (unsigned i = 0; i < 2; i++) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
            stw_le_p(&st_buf[i * 2], (uint16_t)(v >> sel4));
        }
        memcpy(&st_buf[4], &env->esp_pie.q[qu][8], 4);
        for (unsigned i = 2; i < 4; i++) {
            int16_t v = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
            stw_le_p(&st_buf[4 + i * 2], (uint16_t)(v >> sel4));
        }
        stw_le_p(&st_buf[12], t_re);
        stw_le_p(&st_buf[14], t_im);
    }

    uint32_t addr = pie_get_gpr(env, rs1);
    uint32_t inc = pie_get_gpr(env, rs2);
    pie_store_bytes(env, addr, st_buf, 16, ra);
    pie_set_gpr(env, rs1, addr + inc);
}

void helper_esp_fft_r2bf(CPURISCVState *env, uint32_t desc)
{
    pie_check_enabled(env, GETPC());
    unsigned qz = extract32(desc, 0, 3);
    unsigned qv = extract32(desc, 3, 3);
    unsigned qx = extract32(desc, 6, 3);
    unsigned qy = extract32(desc, 9, 3);
    unsigned sel2 = extract32(desc, 12, 1);
    bool sat = extract32(desc, 13, 1);

    uint8_t op_a[16], op_b[16];
    if (sel2 == 0) {
        memcpy(&op_a[0], &env->esp_pie.q[qx][0], 8);
        memcpy(&op_a[8], &env->esp_pie.q[qy][0], 8);
        memcpy(&op_b[0], &env->esp_pie.q[qx][8], 8);
        memcpy(&op_b[8], &env->esp_pie.q[qy][8], 8);
    } else {
        memcpy(&op_a[0],  &env->esp_pie.q[qx][0], 4);
        memcpy(&op_a[4],  &env->esp_pie.q[qx][8], 4);
        memcpy(&op_a[8],  &env->esp_pie.q[qy][0], 4);
        memcpy(&op_a[12], &env->esp_pie.q[qy][8], 4);
        memcpy(&op_b[0],  &env->esp_pie.q[qx][4], 4);
        memcpy(&op_b[4],  &env->esp_pie.q[qx][12], 4);
        memcpy(&op_b[8],  &env->esp_pie.q[qy][4], 4);
        memcpy(&op_b[12], &env->esp_pie.q[qy][12], 4);
    }

    uint8_t rz[16], rv[16];
    for (unsigned i = 0; i < 4; i++) {
        int32_t a0 = (int16_t)lduw_le_p(&op_a[i * 2]);
        int32_t b0 = (int16_t)lduw_le_p(&op_b[i * 2]);
        int32_t a1 = (int16_t)lduw_le_p(&op_a[8 + i * 2]);
        int32_t b1 = (int16_t)lduw_le_p(&op_b[8 + i * 2]);
        int32_t s0 = a0 + b0, d0 = a0 - b0;
        int32_t s1 = a1 + b1, d1 = a1 - b1;
        if (sat) {
            s0 = (int32_t)pie_clamp_s(env, s0, INT16_MIN, INT16_MAX);
            d0 = (int32_t)pie_clamp_s(env, d0, INT16_MIN, INT16_MAX);
            s1 = (int32_t)pie_clamp_s(env, s1, INT16_MIN, INT16_MAX);
            d1 = (int32_t)pie_clamp_s(env, d1, INT16_MIN, INT16_MAX);
        }
        stw_le_p(&rz[i * 2], (uint16_t)s0);
        stw_le_p(&rz[8 + i * 2], (uint16_t)d0);
        stw_le_p(&rv[i * 2], (uint16_t)s1);
        stw_le_p(&rv[8 + i * 2], (uint16_t)d1);
    }
    memcpy(env->esp_pie.q[qz], rz, 16);
    memcpy(env->esp_pie.q[qv], rv, 16);
}

void helper_esp_fft_r2bf_st_incp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qz = extract32(desc, 0, 3);
    unsigned qx = extract32(desc, 3, 3);
    unsigned qy = extract32(desc, 6, 3);
    unsigned rs1 = extract32(desc, 9, 5);
    unsigned sel4 = extract32(desc, 14, 2);
    bool sat = extract32(desc, 16, 1);

    uint8_t rz[16], st_buf[16];
    for (unsigned i = 0; i < 8; i++) {
        int32_t a = (int16_t)lduw_le_p(&env->esp_pie.q[qx][i * 2]);
        int32_t b = (int16_t)lduw_le_p(&env->esp_pie.q[qy][i * 2]);
        int32_t diff = a - b;
        int32_t sum = (a + b) >> sel4;
        if (sat) {
            diff = (int32_t)pie_clamp_s(env, diff, INT16_MIN, INT16_MAX);
            sum = (int32_t)pie_clamp_s(env, sum, INT16_MIN, INT16_MAX);
        }
        stw_le_p(&rz[i * 2], (uint16_t)diff);
        stw_le_p(&st_buf[i * 2], (uint16_t)sum);
    }

    uint32_t addr = pie_get_gpr(env, rs1);
    pie_store_bytes(env, addr, st_buf, 16, ra);
    memcpy(env->esp_pie.q[qz], rz, 16);
    pie_set_gpr(env, rs1, addr + 16);
}

void helper_esp_fft_vst_r32_decp(CPURISCVState *env, uint32_t desc)
{
    uintptr_t ra = GETPC();
    pie_check_enabled(env, ra);
    unsigned qu = extract32(desc, 0, 3);
    unsigned rs1 = extract32(desc, 3, 5);
    unsigned sel2 = extract32(desc, 8, 1);
    uint8_t st_buf[16];

    for (unsigned w = 0; w < 4; w++) {
        unsigned src_w = 3 - w;
        int16_t lo = (int16_t)lduw_le_p(&env->esp_pie.q[qu][src_w * 4]);
        int16_t hi = (int16_t)lduw_le_p(&env->esp_pie.q[qu][src_w * 4 + 2]);
        stw_le_p(&st_buf[w * 4], (uint16_t)(lo >> sel2));
        stw_le_p(&st_buf[w * 4 + 2], (uint16_t)(hi >> sel2));
    }

    uint32_t addr = pie_get_gpr(env, rs1);
    pie_store_bytes(env, addr, st_buf, 16, ra);
    pie_set_gpr(env, rs1, addr - 16);
}
