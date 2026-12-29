/*
 * Espressif Hardware Loop (Xesploop) translation routines.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

static void gen_esp_hwlp_check(DisasContext *ctx)
{
    TCGv cur_pc = tcg_temp_new();
    TCGv end0 = tcg_temp_new();
    TCGv end1 = tcg_temp_new();
    TCGLabel *l_hit = gen_new_label();
    TCGLabel *l_done = gen_new_label();

    /* ctx->base.pc_next has already been advanced by ctx->cur_insn_len. */
    gen_pc_plus_diff(cur_pc, ctx, -ctx->cur_insn_len);
    if (get_xl(ctx) == MXL_RV32) {
        tcg_gen_ext32u_tl(cur_pc, cur_pc);
    }
    tcg_gen_ld32u_tl(end0, tcg_env, offsetof(CPURISCVState, esp_hwlp.end[0]));
    tcg_gen_brcond_tl(TCG_COND_EQ, cur_pc, end0, l_hit);
    tcg_gen_ld32u_tl(end1, tcg_env, offsetof(CPURISCVState, esp_hwlp.end[1]));
    tcg_gen_brcond_tl(TCG_COND_NE, cur_pc, end1, l_done);

    gen_set_label(l_hit);
    {
        TCGv next_pc = tcg_temp_new();
        gen_pc_plus_diff(next_pc, ctx, 0);
        gen_helper_esp_hwlp_step(cpu_pc, tcg_env, cur_pc, next_pc);
        lookup_and_goto_ptr(ctx);
    }

    gen_set_label(l_done);
}

static bool esp_hwlp_end_tb(DisasContext *ctx)
{
    /*
     * Changing loop configuration may change TB_FLAGS.ESP_HWLP_ACTIVE,
     * so end the TB and look up the next TB with updated flags.
     */
    gen_update_pc(ctx, ctx->cur_insn_len);
    exit_tb(ctx);
    ctx->base.is_jmp = DISAS_NORETURN;
    return true;
}

static bool trans_esp_lp_setupi(DisasContext *ctx, arg_esp_lp_setupi *a)
{
    TCGv pc = tcg_temp_new();

    decode_save_opc(ctx, 0);
    gen_pc_plus_diff(pc, ctx, 0);
    gen_helper_esp_hwlp_setup(tcg_env, tcg_constant_i32(a->id),
                              pc, tcg_constant_tl(a->off),
                              tcg_constant_tl(a->count));
    return esp_hwlp_end_tb(ctx);
}

static bool trans_esp_lp_setup(DisasContext *ctx, arg_esp_lp_setup *a)
{
    TCGv pc = tcg_temp_new();
    TCGv cnt = get_gpr(ctx, a->rs1, EXT_ZERO);

    decode_save_opc(ctx, 0);
    gen_pc_plus_diff(pc, ctx, 0);
    gen_helper_esp_hwlp_setup(tcg_env, tcg_constant_i32(a->id),
                              pc, tcg_constant_tl(a->off), cnt);
    return esp_hwlp_end_tb(ctx);
}

static bool trans_esp_lp_starti(DisasContext *ctx, arg_esp_lp_off *a)
{
    TCGv pc = tcg_temp_new();

    decode_save_opc(ctx, 0);
    gen_pc_plus_diff(pc, ctx, 0);
    gen_helper_esp_hwlp_starti(tcg_env, tcg_constant_i32(a->id),
                               pc, tcg_constant_tl(a->off));
    return esp_hwlp_end_tb(ctx);
}

static bool trans_esp_lp_endi(DisasContext *ctx, arg_esp_lp_off *a)
{
    TCGv pc = tcg_temp_new();

    decode_save_opc(ctx, 0);
    gen_pc_plus_diff(pc, ctx, 0);
    gen_helper_esp_hwlp_endi(tcg_env, tcg_constant_i32(a->id),
                             pc, tcg_constant_tl(a->off));
    return esp_hwlp_end_tb(ctx);
}

static bool trans_esp_lp_counti(DisasContext *ctx, arg_esp_lp_counti *a)
{
    decode_save_opc(ctx, 0);
    gen_helper_esp_hwlp_count(tcg_env, tcg_constant_i32(a->id),
                              tcg_constant_tl(a->count));
    return esp_hwlp_end_tb(ctx);
}

static bool trans_esp_lp_count(DisasContext *ctx, arg_esp_lp_count *a)
{
    TCGv cnt = get_gpr(ctx, a->rs1, EXT_ZERO);

    decode_save_opc(ctx, 0);
    gen_helper_esp_hwlp_count(tcg_env, tcg_constant_i32(a->id), cnt);
    return esp_hwlp_end_tb(ctx);
}
