/*
 * Espressif Processor Instruction Extension (PIE / Xespv) translation routines.
 *
 * Version-independent: any PIE decoder (xespv2p1.decode, xespv2p2.decode,
 * future xespv3p0.decode) dispatches into these shared trans_esp_* handlers.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static inline bool esp_pie_call1(DisasContext *ctx,
                                 void (*helper)(TCGv_env, TCGv_i32),
                                 uint32_t desc)
{
    decode_save_opc(ctx, 0);
    helper(tcg_env, tcg_constant_i32(desc));
    return true;
}

static inline bool esp_pie_call2(DisasContext *ctx,
                                 void (*helper)(TCGv_env, TCGv_i32, TCGv_i32),
                                 uint32_t desc, int32_t imm)
{
    decode_save_opc(ctx, 0);
    helper(tcg_env, tcg_constant_i32(desc), tcg_constant_i32(imm));
    return true;
}

static bool trans_esp_addsubx(DisasContext *ctx, arg_esp_addsubx *a)
{
    uint32_t desc = (a->rd & 0x1f) | ((a->rs1 & 0x1f) << 5) |
                    ((a->rs2 & 0x1f) << 10) | ((a->sh & 3) << 15) |
                    ((a->is_sub & 1) << 17);
    return esp_pie_call1(ctx, gen_helper_esp_addsubx, desc);
}

static bool trans_esp_sat(DisasContext *ctx, arg_esp_sat *a)
{
    uint32_t desc = (a->rd & 0x1f) | ((a->rs1 & 0x1f) << 5) |
                    ((a->rs2 & 0x1f) << 10);
    return esp_pie_call1(ctx, gen_helper_esp_sat, desc);
}

static bool trans_esp_vbit(DisasContext *ctx, arg_esp_vbit *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) |
                    ((a->qy & 7) << 6) | ((a->op & 3) << 9);
    return esp_pie_call1(ctx, gen_helper_esp_vbit, desc);
}

static bool trans_esp_zero_q(DisasContext *ctx, arg_esp_zero_q *a)
{
    return esp_pie_call1(ctx, gen_helper_esp_zero, 0 | ((a->qz & 7) << 2));
}

static bool trans_esp_zero_qacc(DisasContext *ctx, arg_esp_zero_qacc *a)
{
    return esp_pie_call1(ctx, gen_helper_esp_zero, 1);
}

static bool trans_esp_zero_xacc(DisasContext *ctx, arg_esp_zero_xacc *a)
{
    return esp_pie_call1(ctx, gen_helper_esp_zero, 2);
}

static bool trans_esp_movx_r(DisasContext *ctx, arg_esp_movx_r *a)
{
    uint32_t desc = (a->rd & 0x1f) | ((a->reg & 0xf) << 5);
    return esp_pie_call1(ctx, gen_helper_esp_movx_r, desc);
}

static bool trans_esp_movx_w(DisasContext *ctx, arg_esp_movx_w *a)
{
    uint32_t desc = (a->rs1 & 0x1f) | ((a->reg & 0xf) << 5);
    return esp_pie_call1(ctx, gen_helper_esp_movx_w, desc);
}

static bool trans_esp_movi_a(DisasContext *ctx, arg_esp_movi_a *a)
{
    uint32_t desc = (a->qy & 7) | ((a->rd & 0x1f) << 3) |
                    ((a->sel & 0xf) << 8) | ((a->ew & 3) << 12);
    return esp_pie_call1(ctx, gen_helper_esp_movi_a, desc);
}

static bool trans_esp_movi_q(DisasContext *ctx, arg_esp_movi_q *a)
{
    uint32_t desc = (a->qy & 7) | ((a->rs1 & 0x1f) << 3) |
                    ((a->sel & 0xf) << 8) | ((a->ew & 3) << 12);
    return esp_pie_call1(ctx, gen_helper_esp_movi_q, desc);
}

static bool trans_esp_mov_qacc(DisasContext *ctx, arg_esp_mov_qacc *a)
{
    uint32_t desc = (a->qu & 7) | ((a->ew & 3) << 3) |
                    ((a->is_signed & 1) << 5);
    return esp_pie_call1(ctx, gen_helper_esp_mov_qacc, desc);
}

static bool trans_esp_vext(DisasContext *ctx, arg_esp_vext *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qv & 7) << 3) |
                    ((a->qw & 7) << 6) | ((a->ew & 3) << 9) |
                    ((a->is_signed & 1) << 11);
    return esp_pie_call1(ctx, gen_helper_esp_vext, desc);
}

static bool trans_esp_vzip(DisasContext *ctx, arg_esp_vzip *a)
{
    uint32_t desc = (a->qx & 7) | ((a->qy & 7) << 3) |
                    ((a->ew & 3) << 6) | ((a->is_unzip & 1) << 8);
    return esp_pie_call1(ctx, gen_helper_esp_vzip, desc);
}

static bool trans_esp_vzipt(DisasContext *ctx, arg_esp_vzipt *a)
{
    uint32_t desc = (a->qx & 7) | ((a->qy & 7) << 3) |
                    ((a->qw & 7) << 6) | ((a->ew & 3) << 9) |
                    ((a->is_unzip & 1) << 11);
    return esp_pie_call1(ctx, gen_helper_esp_vzipt, desc);
}

static bool trans_esp_vabs(DisasContext *ctx, arg_esp_vabs *a)
{
    uint32_t desc = (a->qv & 7) | ((a->qy & 7) << 3) | ((a->ew & 3) << 6);
    return esp_pie_call1(ctx, gen_helper_esp_vabs, desc);
}

static bool trans_esp_vaddsub(DisasContext *ctx, arg_esp_vaddsub *a)
{
    uint32_t desc = (a->qv & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->qu & 7) << 9) | ((a->rs1 & 0x1f) << 12) |
                    ((a->ew & 3) << 17) | ((a->is_signed & 1) << 19) |
                    ((a->is_sub & 1) << 20) | ((a->sat & 1) << 21) |
                    ((a->mem & 7) << 22);
    return esp_pie_call1(ctx, gen_helper_esp_vaddsub, desc);
}

static bool trans_esp_vsaddsub(DisasContext *ctx, arg_esp_vsaddsub *a)
{
    uint32_t desc = (a->qv & 7) | ((a->qx & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->ew & 3) << 11) |
                    ((a->is_signed & 1) << 13) | ((a->is_sub & 1) << 14) |
                    ((a->sat & 1) << 15);
    return esp_pie_call1(ctx, gen_helper_esp_vsaddsub, desc);
}

static bool trans_esp_vminmax(DisasContext *ctx, arg_esp_vminmax *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->qu & 7) << 9) | ((a->rs1 & 0x1f) << 12) |
                    ((a->ew & 3) << 17) | ((a->is_signed & 1) << 19) |
                    ((a->is_min & 1) << 20) | ((a->mem & 7) << 21);
    return esp_pie_call1(ctx, gen_helper_esp_vminmax, desc);
}

static bool trans_esp_vminmax_a(DisasContext *ctx, arg_esp_vminmax_a *a)
{
    uint32_t desc = (a->qw & 7) | ((a->rd & 0x1f) << 3) |
                    ((a->ew & 3) << 8) | ((a->is_signed & 1) << 10) |
                    ((a->is_min & 1) << 11);
    return esp_pie_call1(ctx, gen_helper_esp_vminmax_a, desc);
}

static bool trans_esp_vcmp(DisasContext *ctx, arg_esp_vcmp *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->ew & 3) << 9) | ((a->is_signed & 1) << 11) |
                    ((a->cmp_op & 3) << 12);
    return esp_pie_call1(ctx, gen_helper_esp_vcmp, desc);
}

static bool trans_esp_vclamp_s16(DisasContext *ctx, arg_esp_vclamp_s16 *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->sel & 0xf) << 6);
    return esp_pie_call1(ctx, gen_helper_esp_vclamp_s16, desc);
}

static bool trans_esp_vsat(DisasContext *ctx, arg_esp_vsat *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->rs2 & 0x1f) << 11) |
                    ((a->ew & 3) << 16) | ((a->is_signed & 1) << 18);
    return esp_pie_call1(ctx, gen_helper_esp_vsat, desc);
}

static bool trans_esp_vrelu(DisasContext *ctx, arg_esp_vrelu *a)
{
    uint32_t desc = (a->qy & 7) | ((a->rs1 & 0x1f) << 3) |
                    ((a->rs2 & 0x1f) << 8) | ((a->ew & 3) << 13) |
                    ((a->sat & 1) << 15) | ((a->rm & 7) << 16);
    return esp_pie_call1(ctx, gen_helper_esp_vrelu, desc);
}

static bool trans_esp_vprelu(DisasContext *ctx, arg_esp_vprelu *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qy & 7) << 3) | ((a->qx & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->ew & 3) << 14) |
                    ((a->sat & 1) << 16) | ((a->rm & 7) << 17);
    return esp_pie_call1(ctx, gen_helper_esp_vprelu, desc);
}

static bool trans_esp_vmul(DisasContext *ctx, arg_esp_vmul *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->qu & 7) << 9) | ((a->rs1 & 0x1f) << 12) |
                    ((a->ew & 3) << 17) | ((a->is_signed & 1) << 19) |
                    ((a->sat & 1) << 20) | ((a->rm & 7) << 21) |
                    ((a->mem & 7) << 24);
    return esp_pie_call1(ctx, gen_helper_esp_vmul, desc);
}

static bool trans_esp_vmul_wide(DisasContext *ctx, arg_esp_vmul_wide *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qv & 7) << 3) | ((a->qx & 7) << 6) |
                    ((a->qy & 7) << 9) | ((a->ew & 3) << 12) |
                    ((a->rm & 7) << 14);
    return esp_pie_call1(ctx, gen_helper_esp_vmul_wide, desc);
}

static bool trans_esp_cmul(DisasContext *ctx, arg_esp_cmul *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->qu & 7) << 9) | ((a->rs1 & 0x1f) << 12) |
                    ((a->ew & 3) << 17) | ((a->is_signed & 1) << 19) |
                    ((a->sat & 1) << 20) | ((a->rm & 7) << 21) |
                    ((a->sel & 3) << 24) | ((a->mem & 7) << 26);
    return esp_pie_call1(ctx, gen_helper_esp_cmul, desc);
}

static bool trans_esp_vmulas(DisasContext *ctx, arg_esp_vmulas *a)
{
    uint32_t desc = (a->qx & 7) | ((a->qy & 7) << 3) | ((a->qu & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->rs2 & 0x1f) << 14) |
                    ((a->ew & 3) << 19) | ((a->is_signed & 1) << 21) |
                    ((a->is_xacc & 1) << 22) | ((a->sat & 1) << 23) |
                    ((a->mem & 7) << 24);
    return esp_pie_call2(ctx, gen_helper_esp_vmulas, desc, a->imm);
}

static bool trans_esp_vcmulas(DisasContext *ctx, arg_esp_vcmulas *a)
{
    uint32_t desc = (a->qx & 7) | ((a->qy & 7) << 3) | ((a->qu & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->rs2 & 0x1f) << 14) |
                    ((a->ew & 3) << 19) | ((a->is_hi & 1) << 21) |
                    ((a->sat & 1) << 22) | ((a->mem & 7) << 23);
    return esp_pie_call2(ctx, gen_helper_esp_vcmulas, desc, a->imm);
}

static bool trans_esp_vsmulas(DisasContext *ctx, arg_esp_vsmulas *a)
{
    uint32_t desc = (a->qx & 7) | ((a->qy & 7) << 3) | ((a->qu & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->sel & 0xf) << 14) |
                    ((a->ew & 3) << 18) | ((a->is_signed & 1) << 20) |
                    ((a->sat & 1) << 21) | ((a->mem & 7) << 22);
    return esp_pie_call1(ctx, gen_helper_esp_vsmulas, desc);
}

static bool trans_esp_srcmb(DisasContext *ctx, arg_esp_srcmb *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qw & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->ew & 3) << 11) |
                    ((a->is_signed & 1) << 13) | ((a->is_vec & 1) << 14) |
                    ((a->sat & 1) << 15) | ((a->rm & 7) << 16);
    return esp_pie_call1(ctx, gen_helper_esp_srcmb, desc);
}

static bool trans_esp_srs_xacc(DisasContext *ctx, arg_esp_srs_xacc *a)
{
    uint32_t desc = (a->rd & 0x1f) | ((a->rs1 & 0x1f) << 5) |
                    ((a->is_signed & 1) << 10) | ((a->sat & 1) << 11) |
                    ((a->rm & 7) << 12);
    return esp_pie_call1(ctx, gen_helper_esp_srs_xacc, desc);
}

static bool trans_esp_vsl_32(DisasContext *ctx, arg_esp_vsl_32 *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qy & 7) << 3) |
                    ((a->is_signed & 1) << 6) | ((a->sat & 1) << 7);
    return esp_pie_call1(ctx, gen_helper_esp_vsl_32, desc);
}

static bool trans_esp_vsr_32(DisasContext *ctx, arg_esp_vsr_32 *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qy & 7) << 3) |
                    ((a->is_signed & 1) << 6) | ((a->rm & 7) << 7);
    return esp_pie_call1(ctx, gen_helper_esp_vsr_32, desc);
}

static bool trans_esp_vshiftd(DisasContext *ctx, arg_esp_vshiftd *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qy & 7) << 3) | ((a->qw & 7) << 6) |
                    ((a->ew & 3) << 9) | ((a->is_right & 1) << 11) |
                    ((a->sat & 1) << 12) | ((a->rm & 7) << 13);
    return esp_pie_call1(ctx, gen_helper_esp_vshiftd, desc);
}

static bool trans_esp_slrci_2q(DisasContext *ctx, arg_esp_slrci_2q *a)
{
    uint32_t desc = (a->qy & 7) | ((a->qw & 7) << 3) |
                    ((a->sel & 0xf) << 6) | ((a->is_right & 1) << 10);
    return esp_pie_call1(ctx, gen_helper_esp_slrci_2q, desc);
}

static bool trans_esp_slrcxxp_2q(DisasContext *ctx, arg_esp_slrcxxp_2q *a)
{
    uint32_t desc = (a->qy & 7) | ((a->qw & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->rs2 & 0x1f) << 11) |
                    ((a->is_right & 1) << 16);
    return esp_pie_call1(ctx, gen_helper_esp_slrcxxp_2q, desc);
}

static bool trans_esp_src_q(DisasContext *ctx, arg_esp_src_q *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qw & 7) << 3) |
                    ((a->qy & 7) << 6) | ((a->qup & 1) << 9);
    return esp_pie_call1(ctx, gen_helper_esp_src_q, desc);
}

static bool trans_esp_src_q_ld(DisasContext *ctx, arg_esp_src_q_ld *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qw & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->rs2 & 0x1f) << 14) |
                    ((a->is_xp & 1) << 19);
    return esp_pie_call2(ctx, gen_helper_esp_src_q_ld, desc, a->imm);
}

static bool trans_esp_srcq_st_incp(DisasContext *ctx, arg_esp_srcq_st_incp *a)
{
    uint32_t desc = (a->qw & 7) | ((a->qy & 7) << 3) | ((a->rs1 & 0x1f) << 6);
    return esp_pie_call1(ctx, gen_helper_esp_srcq_st_incp, desc);
}

static bool trans_esp_vldst(DisasContext *ctx, arg_esp_vldst *a)
{
    uint32_t desc = (a->qu & 7) | ((a->rs1 & 0x1f) << 3) |
                    ((a->rs2 & 0x1f) << 8) | ((a->is_st & 1) << 13) |
                    ((a->kind & 3) << 14) | ((a->is_xp & 1) << 16);
    return esp_pie_call2(ctx, gen_helper_esp_vldst, desc, a->imm);
}

static bool trans_esp_ld_usar(DisasContext *ctx, arg_esp_ld_usar *a)
{
    uint32_t desc = (a->qu & 7) | ((a->rs1 & 0x1f) << 3) |
                    ((a->rs2 & 0x1f) << 8) | ((a->is_xp & 1) << 13);
    return esp_pie_call2(ctx, gen_helper_esp_ld_usar, desc, a->imm);
}

static bool trans_esp_vldbc(DisasContext *ctx, arg_esp_vldbc *a)
{
    uint32_t desc = (a->qu & 7) | ((a->rs1 & 0x1f) << 3) |
                    ((a->rs2 & 0x1f) << 8) | ((a->ew & 3) << 13) |
                    ((a->is_xp & 1) << 15);
    return esp_pie_call2(ctx, gen_helper_esp_vldbc, desc, a->imm);
}

static bool trans_esp_vldhbc_16_incp(DisasContext *ctx,
                                     arg_esp_vldhbc_16_incp *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qz & 7) << 3) | ((a->rs1 & 0x1f) << 6);
    return esp_pie_call1(ctx, gen_helper_esp_vldhbc_16_incp, desc);
}

static bool trans_esp_vldext(DisasContext *ctx, arg_esp_vldext *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qz & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->rs2 & 0x1f) << 11) |
                    ((a->ew & 3) << 16) | ((a->is_signed & 1) << 18) |
                    ((a->is_xp & 1) << 19);
    return esp_pie_call2(ctx, gen_helper_esp_vldext, desc, a->imm);
}

static bool trans_esp_ldqa(DisasContext *ctx, arg_esp_ldqa *a)
{
    uint32_t desc = (a->rs1 & 0x1f) | ((a->rs2 & 0x1f) << 5) |
                    ((a->ew & 3) << 10) | ((a->is_signed & 1) << 12) |
                    ((a->is_xp & 1) << 13);
    return esp_pie_call2(ctx, gen_helper_esp_ldqa, desc, a->imm);
}

static bool trans_esp_qacc_ldst(DisasContext *ctx, arg_esp_qacc_ldst *a)
{
    uint32_t desc = (a->rs1 & 0x1f) | ((a->is_st & 1) << 5) |
                    ((a->qtr & 3) << 6);
    return esp_pie_call2(ctx, gen_helper_esp_qacc_ldst, desc, a->imm);
}

static bool trans_esp_ua_state_ldst(DisasContext *ctx, arg_esp_ua_state_ldst *a)
{
    uint32_t desc = (a->rs1 & 0x1f) | ((a->is_st & 1) << 5);
    return esp_pie_call2(ctx, gen_helper_esp_ua_state_ldst, desc, a->imm);
}

static bool trans_esp_ld_xacc_ip(DisasContext *ctx, arg_esp_ld_xacc_ip *a)
{
    uint32_t desc = (a->rs1 & 0x1f);
    return esp_pie_call2(ctx, gen_helper_esp_xacc_ldst, desc, a->imm);
}

static bool trans_esp_st_xacc_ip(DisasContext *ctx, arg_esp_st_xacc_ip *a)
{
    uint32_t desc = (a->rs1 & 0x1f) | (1U << 5) | ((a->is_signed & 1) << 6);
    return esp_pie_call2(ctx, gen_helper_esp_xacc_ldst, desc, a->imm);
}

static bool trans_esp_ldstxq_32(DisasContext *ctx, arg_esp_ldstxq_32 *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qw & 7) << 3) |
                    ((a->rs1 & 0x1f) << 6) | ((a->sel4 & 3) << 11) |
                    ((a->sel8 & 7) << 13) | ((a->is_st & 1) << 16);
    return esp_pie_call1(ctx, gen_helper_esp_ldstxq_32, desc);
}

static bool trans_esp_fft_ams_ld(DisasContext *ctx, arg_esp_fft_ams_ld *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qz & 7) << 3) | ((a->qv & 7) << 6) |
                    ((a->qx & 7) << 9) | ((a->qw & 7) << 12) |
                    ((a->qy & 7) << 15) | ((a->rs1 & 0x1f) << 18) |
                    ((a->sel & 1) << 23) | ((a->sat & 1) << 24) |
                    ((a->mode & 3) << 25);
    return esp_pie_call1(ctx, gen_helper_esp_fft_ams_ld, desc);
}

static bool trans_esp_fft_ams_st_incp(DisasContext *ctx,
                                      arg_esp_fft_ams_st_incp *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qz & 7) << 3) | ((a->qx & 7) << 6) |
                    ((a->qw & 7) << 9) | ((a->qy & 7) << 12) |
                    ((a->rs1 & 0x1f) << 15) | ((a->rs2 & 0x1f) << 20) |
                    ((a->sel & 1) << 25) | ((a->sat & 1) << 26);
    return esp_pie_call1(ctx, gen_helper_esp_fft_ams_st_incp, desc);
}

static bool trans_esp_fft_bitrev(DisasContext *ctx, arg_esp_fft_bitrev *a)
{
    uint32_t desc = (a->qv & 7) | ((a->rs1 & 0x1f) << 3);
    return esp_pie_call1(ctx, gen_helper_esp_fft_bitrev, desc);
}

static bool trans_esp_fft_cmul_ld_xp(DisasContext *ctx,
                                     arg_esp_fft_cmul_ld_xp *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qz & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->qx & 7) << 9) | ((a->rs1 & 0x1f) << 12) |
                    ((a->rs2 & 0x1f) << 17) | ((a->sel & 7) << 22) |
                    ((a->sat & 1) << 25);
    return esp_pie_call1(ctx, gen_helper_esp_fft_cmul_ld_xp, desc);
}

static bool trans_esp_fft_cmul_st_xp(DisasContext *ctx,
                                     arg_esp_fft_cmul_st_xp *a)
{
    uint32_t desc = (a->qu & 7) | ((a->qy & 7) << 3) | ((a->qx & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->rs2 & 0x1f) << 14) |
                    ((a->sel8 & 7) << 19) | ((a->upd & 3) << 22) |
                    ((a->sel4 & 3) << 24) | ((a->sat & 1) << 26);
    return esp_pie_call1(ctx, gen_helper_esp_fft_cmul_st_xp, desc);
}

static bool trans_esp_fft_r2bf(DisasContext *ctx, arg_esp_fft_r2bf *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qv & 7) << 3) | ((a->qx & 7) << 6) |
                    ((a->qy & 7) << 9) | ((a->sel & 1) << 12) |
                    ((a->sat & 1) << 13);
    return esp_pie_call1(ctx, gen_helper_esp_fft_r2bf, desc);
}

static bool trans_esp_fft_r2bf_st_incp(DisasContext *ctx,
                                       arg_esp_fft_r2bf_st_incp *a)
{
    uint32_t desc = (a->qz & 7) | ((a->qx & 7) << 3) | ((a->qy & 7) << 6) |
                    ((a->rs1 & 0x1f) << 9) | ((a->sel & 3) << 14) |
                    ((a->sat & 1) << 16);
    return esp_pie_call1(ctx, gen_helper_esp_fft_r2bf_st_incp, desc);
}

static bool trans_esp_fft_vst_r32_decp(DisasContext *ctx,
                                       arg_esp_fft_vst_r32_decp *a)
{
    uint32_t desc = (a->qu & 7) | ((a->rs1 & 0x1f) << 3) | ((a->sel & 1) << 8);
    return esp_pie_call1(ctx, gen_helper_esp_fft_vst_r32_decp, desc);
}
