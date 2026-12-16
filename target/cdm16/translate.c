#include "qemu/osdep.h"

#include "cpu.h"
#include "exec/translation-block.h"
#include "exec/translator.h"
#include "exec/helper-proto.h"
#include "exec/helper-gen.h"
#include "tcg/tcg-op.h"

#include "translate.h"
#include "decode.h"

#define HELPER_H "helper.h"
#include "exec/helper-info.c.inc"
#undef HELPER_H

typedef struct DisasContext {
    DisasContextBase base;
} DisasContext;

static TCGv_i32 cpu_regs[CDM16_NUM_REGS];
static TCGv_i32 cpu_sp;
static TCGv_i32 cpu_pc;
static TCGv_i32 cpu_ps;

/*
 * PC and SP must be word-aligned. Raise an exception before writing an odd
 * value.
 */
static void cdm16_gen_write_aligned(TCGv_i32 dst, TCGv_i32 value,
                                    unsigned exception, uint32_t fault_pc)
{
    TCGLabel *aligned = gen_new_label();
    TCGv_i32 value16 = tcg_temp_new_i32();
    TCGv_i32 odd = tcg_temp_new_i32();

    tcg_gen_andi_i32(value16, value, 0xffff);
    tcg_gen_andi_i32(odd, value16, 1);
    tcg_gen_brcondi_i32(TCG_COND_EQ, odd, 0, aligned);
    cdm16_gen_exception(exception, fault_pc);

    gen_set_label(aligned);
    tcg_gen_mov_i32(dst, value16);
}

void cdm16_gen_write_pc(TCGv_i32 value, uint32_t fault_pc)
{
    cdm16_gen_write_aligned(cpu_pc, value, CDM16_EXCP_UNALIGNED_PC, fault_pc);
}

void cdm16_gen_write_sp(TCGv_i32 value, uint32_t fault_pc)
{
    cdm16_gen_write_aligned(cpu_sp, value, CDM16_EXCP_UNALIGNED_SP, fault_pc);
}

TCGv_i32 cdm16_tcg_reg(unsigned reg)
{
    g_assert(reg < CDM16_NUM_REGS);
    return cpu_regs[reg];
}

TCGv_i32 cdm16_tcg_sp(void)
{
    return cpu_sp;
}

TCGv_i32 cdm16_tcg_pc(void)
{
    return cpu_pc;
}

TCGv_i32 cdm16_tcg_ps(void)
{
    return cpu_ps;
}

static TCGLabel *cdm16_gen_odd_uart_word(TCGv_i32 addr, int mmu_idx)
{
    CDM16CPU *cpu = CDM16_CPU(tcg_ctx->cpu);
    TCGLabel *odd;

    if (!cpu->uart_attached || (cpu->harvard && mmu_idx == CDM16_MMU_CODE)) {
        return NULL;
    }

    /* Handle unaligned words separately from the aligned word mapping. */
    odd = gen_new_label();
    tcg_gen_brcondi_i32(TCG_COND_TSTNE, addr, 1, odd);
    return odd;
}

void cdm16_gen_read_word(TCGv_i32 dst, TCGv_i32 addr, int mmu_idx)
{
    CDM16CPU *cpu = CDM16_CPU(tcg_ctx->cpu);
    TCGLabel *odd = cdm16_gen_odd_uart_word(addr, mmu_idx);

    tcg_gen_qemu_ld_i32(dst, addr, mmu_idx, MO_LEUW);
    if (odd) {
        uint16_t registers[] = { cpu->uart_flags_addr, cpu->uart_data_addr };
        int byte_idx = mmu_idx == CDM16_MMU_DATA ? CDM16_MMU_DATA_BYTE
                                               : CDM16_MMU_CODE_BYTE;
        TCGLabel *zero = gen_new_label();
        TCGLabel *done = gen_new_label();

        tcg_gen_br(done);
        gen_set_label(odd);
        for (size_t i = 0; i < ARRAY_SIZE(registers); i++) {
            uint16_t reg = registers[i];
            uint16_t start = (reg & 1) ? reg : reg - 1;

            tcg_gen_brcondi_i32(TCG_COND_EQ, addr, start, zero);
        }
        tcg_gen_qemu_ld_i32(dst, addr, byte_idx, MO_LEUW);
        tcg_gen_br(done);
        gen_set_label(zero);
        tcg_gen_movi_i32(dst, 0);
        gen_set_label(done);
    }
}

void cdm16_gen_write_word(TCGv_i32 value, TCGv_i32 addr)
{
    CDM16CPU *cpu = CDM16_CPU(tcg_ctx->cpu);
    TCGLabel *odd = cdm16_gen_odd_uart_word(addr, CDM16_MMU_DATA);

    tcg_gen_qemu_st_i32(value, addr, CDM16_MMU_DATA, MO_LEUW);
    if (odd) {
        uint16_t registers[] = { cpu->uart_flags_addr, cpu->uart_data_addr };
        TCGLabel *low = gen_new_label();
        TCGLabel *done = gen_new_label();

        tcg_gen_br(done);
        gen_set_label(odd);
        /* Check the starting address before checking the second byte. */
        for (size_t i = 0; i < ARRAY_SIZE(registers); i++) {
            tcg_gen_brcondi_i32(TCG_COND_EQ, addr, registers[i], done);
        }
        for (size_t i = 0; i < ARRAY_SIZE(registers); i++) {
            tcg_gen_brcondi_i32(TCG_COND_EQ, addr,
                                (uint16_t)(registers[i] - 1), low);
        }
        tcg_gen_qemu_st_i32(value, addr, CDM16_MMU_DATA_BYTE, MO_LEUW);
        tcg_gen_br(done);
        gen_set_label(low);
        tcg_gen_qemu_st_i32(value, addr, CDM16_MMU_DATA_BYTE, MO_UB);
        gen_set_label(done);
    }
}

void cdm16_translate_init(void)
{
    static const char *const regnames[CDM16_NUM_REGS] = {
        "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7"
    };

    int i;

    for (i = 0; i < CDM16_NUM_REGS; i++) {
        cpu_regs[i] = tcg_global_mem_new_i32(
            tcg_env, offsetof(CPUCdM16State, regs[i]), regnames[i]);
    }

    cpu_sp = tcg_global_mem_new_i32(tcg_env, offsetof(CPUCdM16State, sp), "sp");
    cpu_pc = tcg_global_mem_new_i32(tcg_env, offsetof(CPUCdM16State, pc), "pc");
    cpu_ps = tcg_global_mem_new_i32(tcg_env, offsetof(CPUCdM16State, ps), "ps");
}

static void cdm16_tr_init_disas_context(DisasContextBase *db, CPUState *cs)
{
    db->max_insns = MIN(db->max_insns, 32);
}

static void cdm16_tr_tb_start(DisasContextBase *db, CPUState *cs)
{
}

static void cdm16_tr_insn_start(DisasContextBase *db, CPUState *cs)
{
    tcg_gen_insn_start(db->pc_next, 0, 0);
}

static void cdm16_tr_translate_insn(DisasContextBase *db, CPUState *cs)
{
    CPUCdM16State *env = cpu_env(cs);

    uint32_t pc = db->pc_next & 0xffff;

    if (pc & 1) {
        cdm16_gen_exception(CDM16_EXCP_UNALIGNED_PC, pc);
        /* End this faulting TB at the next aligned address. */
        db->pc_next++;
        db->is_jmp = DISAS_NORETURN;
        return;
    }

    uint16_t insn = translator_lduw_end(env, db, db->pc_next, MO_LE);
    int size = cdm16_decode_instruction(env, db, insn);

    if (size == 0) {
        cdm16_gen_exception(CDM16_EXCP_INVALID_INSN, db->pc_next);
        db->pc_next = (db->pc_next + 2) & 0xffff;
        db->is_jmp = DISAS_NORETURN;
        return;
    }

    db->pc_next = (db->pc_next + size) & 0xffff;
}

static void cdm16_tr_tb_stop(DisasContextBase *db, CPUState *cs)
{
    if (db->is_jmp == DISAS_NORETURN) {
        /* Translation has already emitted code to leave the TB. */
        return;
    }

    g_assert(db->is_jmp == DISAS_TOO_MANY);
    tcg_gen_movi_i32(cpu_pc, db->pc_next & 0xffff);
    tcg_gen_exit_tb(NULL, 0);
}

static const TranslatorOps cdm16_tr_ops = {
    .init_disas_context = cdm16_tr_init_disas_context,
    .tb_start = cdm16_tr_tb_start,
    .insn_start = cdm16_tr_insn_start,
    .translate_insn = cdm16_tr_translate_insn,
    .tb_stop = cdm16_tr_tb_stop,
};

void cdm16_translate_code(CPUState *cs, TranslationBlock *tb, int *max_insns,
                          vaddr pc, void *host_pc)
{
    DisasContext dc = {};

    translator_loop(cs, tb, max_insns, pc, host_pc, &cdm16_tr_ops, &dc.base,
                    TCG_TYPE_VA);
}

void cdm16_gen_exception(unsigned exception, uint32_t pc)
{
    /* Set the PC that exception entry will save on the stack. */
    tcg_gen_movi_i32(cpu_pc, pc & 0xffff);
    gen_helper_cdm16_raise_exception(tcg_env, tcg_constant_i32(exception));
}

void cdm16_gen_halt(uint16_t next_pc)
{
    tcg_gen_movi_i32(cpu_pc, next_pc);
    gen_helper_halt(tcg_env);
}

void cdm16_gen_wait(uint16_t next_pc)
{
    tcg_gen_movi_i32(cpu_pc, next_pc);
    gen_helper_cdm16_wait(tcg_env);
}
