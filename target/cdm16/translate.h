#ifndef CDM16_TRANSLATE_H
#define CDM16_TRANSLATE_H

#include "tcg/tcg.h"
#include <stdint.h>

TCGv_i32 cdm16_tcg_reg(unsigned reg);
TCGv_i32 cdm16_tcg_sp(void);
TCGv_i32 cdm16_tcg_pc(void);
TCGv_i32 cdm16_tcg_ps(void);

/*
 * Flag inputs a, b, src and result are 16-bit values. wide retains bit 16.
 * carry is the incoming carry (0 or 1), captured before updating PS.
 * Arithmetic V follows the reference emulator's effective second operand.
 */
void cdm16_gen_flags_add(TCGv_i32 a, TCGv_i32 b, TCGv_i32 carry,
                         TCGv_i32 wide, TCGv_i32 result);
void cdm16_gen_flags_sub(TCGv_i32 a, TCGv_i32 b, TCGv_i32 carry,
                         TCGv_i32 wide, TCGv_i32 result);
void cdm16_gen_flags_neg(TCGv_i32 src, TCGv_i32 result);

/* Update Z/N only, preserving C/V. */
void cdm16_gen_flags_zn(TCGv_i32 result);

/* Update C/V/Z/N, clearing C/V. */
void cdm16_gen_flags_logic(TCGv_i32 result);

/* Update C/V/Z/N, taking C from carry and clearing V. */
void cdm16_gen_flags_shift(TCGv_i32 result, TCGv_i32 carry);

void cdm16_gen_exception(unsigned exception, uint32_t pc);
void cdm16_gen_halt(uint16_t next_pc);
void cdm16_gen_wait(uint16_t next_pc);

/* Use fault_pc as the saved PC if the write raises an alignment fault. */
void cdm16_gen_write_pc(TCGv_i32 value, uint32_t fault_pc);
void cdm16_gen_write_sp(TCGv_i32 value, uint32_t fault_pc);

void cdm16_gen_branch(unsigned code, uint16_t target, uint16_t next_pc,
                      uint32_t fault_pc);

/* Opcode group 00000 */
void cdm16_gen_ei(void);
void cdm16_gen_di(void);
void cdm16_gen_rti(uint32_t insn_pc);
void cdm16_gen_jsr_label(uint16_t target, uint32_t insn_pc);
void cdm16_gen_pupc(uint32_t insn_pc);
void cdm16_gen_popc(uint32_t insn_pc);
void cdm16_gen_pusp(uint32_t insn_pc);
void cdm16_gen_posp(uint32_t insn_pc);
void cdm16_gen_pups(uint32_t insn_pc);
void cdm16_gen_pops(uint32_t insn_pc);

/* Opcode group 011 */
void cdm16_gen_lsw(unsigned rd, int32_t imm);
void cdm16_gen_lsb(unsigned rd, int32_t imm);
void cdm16_gen_lssb(unsigned rd, int32_t imm);
void cdm16_gen_ssw(unsigned rd, int32_t imm);
void cdm16_gen_ssb(unsigned rd, int32_t imm);
void cdm16_gen_ldi_short(unsigned rd, int32_t imm);
void cdm16_gen_add_imm(unsigned rd, int32_t imm);
void cdm16_gen_cmp_imm(unsigned rd, int32_t imm);

/* Opcode group 001 */
void cdm16_gen_push_rd(unsigned rd);
void cdm16_gen_pop_rd(unsigned rd);
void cdm16_gen_ldi_16(unsigned rd, uint16_t imm16);
void cdm16_gen_jsrr(unsigned rd, uint32_t insn_pc);
void cdm16_gen_ldsp(unsigned rd);
void cdm16_gen_stsp(unsigned rd, uint32_t fault_pc);
void cdm16_gen_ldps(unsigned rd);
void cdm16_gen_stps(unsigned rd);
void cdm16_gen_ldpc(unsigned rd, uint32_t insn_pc);
void cdm16_gen_stpc(unsigned rd, uint32_t fault_pc);
void cdm16_gen_addsp(unsigned rd, uint32_t fault_pc);

/* Opcode group 01000 */
void cdm16_gen_move(unsigned rs, unsigned rd);

/* Opcode group 01010 */
void cdm16_gen_ldw(unsigned rs, unsigned rd);
void cdm16_gen_ldb(unsigned rs, unsigned rd);
void cdm16_gen_ldsb(unsigned rs, unsigned rd);
void cdm16_gen_lcw(unsigned rs, unsigned rd);
void cdm16_gen_lcb(unsigned rs, unsigned rd);
void cdm16_gen_lcsb(unsigned rs, unsigned rd);
void cdm16_gen_stw(unsigned rs, unsigned rd);
void cdm16_gen_stb(unsigned rs, unsigned rd);

/* Opcode group 100 */
void cdm16_gen_int_imm9(uint16_t vector, uint32_t insn_pc);
void cdm16_gen_reset_imm9(uint16_t vector, uint32_t insn_pc);
void cdm16_gen_push_imm9(int32_t imm, uint32_t insn_pc);
void cdm16_gen_addsp_imm9(int32_t imm, uint32_t insn_pc);
void cdm16_gen_jsr_imm9(int32_t imm, uint32_t insn_pc);

/* Opcode group 1011 */
void cdm16_gen_and(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_or(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_xor(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_bic(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_add(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_addc(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_sub(unsigned rs0, unsigned rs1, unsigned rd);
void cdm16_gen_subc(unsigned rs0, unsigned rs1, unsigned rd);

/* Opcode group 1010 */
void cdm16_gen_ldw_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_ldb_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_ldsb_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_stw_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_stb_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_lcw_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_lcb_add(unsigned rs1, unsigned rs2, unsigned rd);
void cdm16_gen_lcsb_add(unsigned rs1, unsigned rs2, unsigned rd);

/* Opcode group 01011 */
void cdm16_gen_neg(unsigned rs, unsigned rd);
void cdm16_gen_not(unsigned rs, unsigned rd);
void cdm16_gen_sxt(unsigned rs, unsigned rd);
void cdm16_gen_scl(unsigned rs, unsigned rd);

/* Opcode group 01001 */
void cdm16_gen_bit(unsigned rs, unsigned rd);
void cdm16_gen_cmp(unsigned rs, unsigned rd);

/* Opcode group 0001 */
void cdm16_gen_shl(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_shr(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_shra(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_rol(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_ror(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_rcl(unsigned rs, unsigned rd, int32_t shift_val);
void cdm16_gen_rcr(unsigned rs, unsigned rd, int32_t shift_val);

#endif
