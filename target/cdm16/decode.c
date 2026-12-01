#include "qemu/osdep.h"

#include "decode.h"
#include "translate.h"

static int decode_br_abs(CPUCdM16State *env, DisasContextBase *db,
                         uint16_t insn)
{
    unsigned cond = insn & 0xf;

    uint16_t target =
        translator_lduw_end(env, db, (db->pc_next + 2) & 0xffff, MO_LE);

    uint16_t next_pc = (db->pc_next + 4) & 0xffff;

    cdm16_gen_branch(cond, target, next_pc, db->pc_next);
    db->is_jmp = DISAS_NORETURN;
    return 4;
}

static int decode_br_rel(DisasContextBase *db, uint16_t insn)
{
    unsigned cond = (insn >> 9) & 0xf;
    int32_t offset = insn & 0x1ff;

    /* Prefix 110 encodes a negative word displacement. */
    if ((insn >> 13) == 0b110) {
        offset -= 512;
    }

    uint16_t next_pc = (db->pc_next + 2) & 0xffff;
    uint16_t target = (next_pc + offset * 2) & 0xffff;

    cdm16_gen_branch(cond, target, next_pc, db->pc_next);
    db->is_jmp = DISAS_NORETURN;
    return 2;
}

static int decode_00000(CPUCdM16State *env, DisasContextBase *db,
                        uint16_t insn)
{
    /* Encoding: 00000 0000000 op_type(4) */
    if ((insn & 0xfff0u) != 0) {
        return 0;
    }

    unsigned op_type = insn & 0b1111;

    switch (op_type) {
    case 0b0000: /* ZERO is invalid */
    case 0b0001: /* Reserved */
    case 0b0010: /* Reserved */
    case 0b0011: /* Reserved */
        cdm16_gen_exception(CDM16_EXCP_INVALID_INSN, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b0100: /* HALT */
        cdm16_gen_halt((db->pc_next + 2) & 0xffff);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b0101: /* WAIT */
        cdm16_gen_wait((db->pc_next + 2) & 0xffff);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b0110: /* ei */
        cdm16_gen_ei();
        return 2;

    case 0b0111: /* di */
        cdm16_gen_di();
        return 2;

    case 0b1000: { /* jsr labl */
        uint16_t target =
            translator_lduw_end(env, db, (db->pc_next + 2) & 0xffff, MO_LE);

        cdm16_gen_jsr_label(target, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 4;
    }

    case 0b1001: /* rti */
        cdm16_gen_rti(db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b1010: /* pupc */
        cdm16_gen_pupc(db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b1011: /* popc */
        cdm16_gen_popc(db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b1100: /* pusp */
        cdm16_gen_pusp(db->pc_next);
        return 2;

    case 0b1101: /* posp */
        cdm16_gen_posp(db->pc_next);
        return 2;

    case 0b1110: /* pups */
        cdm16_gen_pups(db->pc_next);
        return 2;

    case 0b1111: /* pops */
        cdm16_gen_pops(db->pc_next);
        return 2;

    default:
        return 0;
    }
}

static int decode_0001(uint16_t insn)
{
    /* Encoding: 0001 alu_op(3) shift_val(3) rs(3) rd(3) */
    unsigned alu_op = (insn >> 9) & 0b111;
    unsigned shift_val = ((insn >> 6) & 0b111) + 1;
    unsigned rs = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (alu_op) {
    case 0b000: /* SHL rs rd shift_val */
        cdm16_gen_shl(rs, rd, shift_val);
        return 2;

    case 0b001: /* SHR rs rd shift_val */
        cdm16_gen_shr(rs, rd, shift_val);
        return 2;

    case 0b010: /* SHRA rs rd shift_val */
        cdm16_gen_shra(rs, rd, shift_val);
        return 2;

    case 0b011: /* ROL rs rd shift_val */
        cdm16_gen_rol(rs, rd, shift_val);
        return 2;

    case 0b100: /* ROR rs rd shift_val */
        cdm16_gen_ror(rs, rd, shift_val);
        return 2;

    case 0b101: /* RCL rs rd shift_val */
        cdm16_gen_rcl(rs, rd, shift_val);
        return 2;

    case 0b110: /* RCR rs rd shift_val */
        cdm16_gen_rcr(rs, rd, shift_val);
        return 2;

    default:
        return 0;
    }
}

static int decode_001(CPUCdM16State *env, DisasContextBase *db, uint16_t insn)
{
    /* Encoding: 001 000000 op_type(4) rd(3) */
    unsigned op_type = (insn >> 3) & 0b1111;
    unsigned rd = insn & 0b111;

    switch (op_type) {
    case 0b0000: /* PUSH rd */
        cdm16_gen_push_rd(rd);
        return 2;

    case 0b0001: /* POP rd */
        cdm16_gen_pop_rd(rd);
        return 2;

    case 0b0010: { /* LDI rd, imm16 */
        uint16_t imm16 =
            translator_lduw_end(env, db, (db->pc_next + 2) & 0xffff, MO_LE);
        cdm16_gen_ldi_16(rd, imm16);
        return 4;
    }

    case 0b0011: /* JSRR rd */
        cdm16_gen_jsrr(rd, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b0100: /* LDSP rd */
        cdm16_gen_ldsp(rd);
        return 2;

    case 0b0101: /* STSP rd */
        cdm16_gen_stsp(rd, db->pc_next);
        return 2;

    case 0b0110: /* LDPS rd */
        cdm16_gen_ldps(rd);
        return 2;

    case 0b0111: /* STPS rd */
        cdm16_gen_stps(rd);
        return 2;

    case 0b1000: /* LDPC rd */
        cdm16_gen_ldpc(rd, db->pc_next);
        return 2;

    case 0b1001: /* STPC rd */
        cdm16_gen_stpc(rd, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 0b1010: /* ADDSP rd */
        cdm16_gen_addsp(rd, db->pc_next);
        return 2;
    }

    return 0;
}

static int decode_011(uint16_t insn)
{
    /* Encoding: 011 op_type(4) imm6(6) rd(3) */
    unsigned op_type = (insn >> 9) & 0b1111;
    unsigned rd = insn & 0b111;

    int16_t imm = (insn >> 3) & 0b111111;

    if (op_type & 0b1) {
        imm -= 64;
    }

    switch (op_type >> 1) {
    case 0b000: /* LSW */
        cdm16_gen_lsw(rd, imm);
        return 2;

    case 0b001: /* LSB */
        cdm16_gen_lsb(rd, imm);
        return 2;

    case 0b010: /* LSSB */
        cdm16_gen_lssb(rd, imm);
        return 2;

    case 0b011: /* SSW */
        cdm16_gen_ssw(rd, imm);
        return 2;

    case 0b100: /* SSB */
        cdm16_gen_ssb(rd, imm);
        return 2;

    case 0b101: /* LDI imm6 */
        cdm16_gen_ldi_short(rd, imm);
        return 2;

    case 0b110: /* ADD imm6 */
        cdm16_gen_add_imm(rd, imm);
        return 2;

    case 0b111: /* CMP imm6 */
        cdm16_gen_cmp_imm(rd, imm);
        return 2;
    }

    return 0;
}

static int decode_01000(uint16_t insn)
{
    /* Encoding: 01000 op_type(5) rs(3) rd(3) */
    unsigned op_type = (insn >> 6) & 0b11111;
    unsigned rs = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (op_type) {
    case 0b00000: /* MOV rs, rd */
        cdm16_gen_move(rs, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_01010(uint16_t insn)
{
    /* Encoding: 01010 op_type(5) rs(3) rd(3) */
    unsigned op_type = (insn >> 6) & 0b11111;
    unsigned rs = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (op_type) {
    case 0b00000: /* LDW rs, rd */
        cdm16_gen_ldw(rs, rd);
        return 2;

    case 0b00001: /* LDB rs, rd */
        cdm16_gen_ldb(rs, rd);
        return 2;

    case 0b00010: /* LDSB rs, rd */
        cdm16_gen_ldsb(rs, rd);
        return 2;

    case 0b00011: /* LCW rs, rd */
        cdm16_gen_lcw(rs, rd);
        return 2;

    case 0b00100: /* LCB rs, rd */
        cdm16_gen_lcb(rs, rd);
        return 2;

    case 0b00101: /* LCSB rs, rd */
        cdm16_gen_lcsb(rs, rd);
        return 2;

    case 0b00110: /* STW rs, rd */
        cdm16_gen_stw(rs, rd);
        return 2;

    case 0b00111: /* STB rs, rd */
        cdm16_gen_stb(rs, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_1011(uint16_t insn)
{
    /* Encoding: 1011 alu_op(3) rs1(3) rs0(3) rd(3) */
    unsigned alu_op = (insn >> 9) & 0b111;
    unsigned rs1 = (insn >> 6) & 0b111;
    unsigned rs0 = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (alu_op) {
    case 0b000: /* AND rs0, rs1, rd */
        cdm16_gen_and(rs0, rs1, rd);
        return 2;

    case 0b001: /* OR rs0, rs1, rd */
        cdm16_gen_or(rs0, rs1, rd);
        return 2;

    case 0b010: /* XOR rs0, rs1, rd */
        cdm16_gen_xor(rs0, rs1, rd);
        return 2;

    case 0b011: /* BIC rs0, rs1, rd */
        cdm16_gen_bic(rs0, rs1, rd);
        return 2;

    case 0b100: /* ADD rs0, rs1, rd */
        cdm16_gen_add(rs0, rs1, rd);
        return 2;

    case 0b101: /* ADDC rs0, rs1, rd */
        cdm16_gen_addc(rs0, rs1, rd);
        return 2;

    case 0b110: /* SUB rs0, rs1, rd */
        cdm16_gen_sub(rs0, rs1, rd);
        return 2;

    case 0b111: /* SUBC rs0, rs1, rd */
        cdm16_gen_subc(rs0, rs1, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_1010(uint16_t insn)
{
    /* Encoding: 1010 op_type(3) rs1(3) rs0(3) rd(3) */
    unsigned alu_op = (insn >> 9) & 0b111;
    unsigned rs1 = (insn >> 6) & 0b111;
    unsigned rs0 = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (alu_op) {
    case 0b000: /* LDW rs0, rs1, rd */
        cdm16_gen_ldw_add(rs0, rs1, rd);
        return 2;

    case 0b001: /* LDB rs0, rs1, rd */
        cdm16_gen_ldb_add(rs0, rs1, rd);
        return 2;

    case 0b010: /* LDSB rs0, rs1, rd */
        cdm16_gen_ldsb_add(rs0, rs1, rd);
        return 2;

    case 0b011: /* LCW rs0, rs1, rd */
        cdm16_gen_lcw_add(rs0, rs1, rd);
        return 2;

    case 0b100: /* LCB rs0, rs1, rd */
        cdm16_gen_lcb_add(rs0, rs1, rd);
        return 2;

    case 0b101: /* LCSB rs0, rs1, rd */
        cdm16_gen_lcsb_add(rs0, rs1, rd);
        return 2;

    case 0b110: /* STW rs0, rs1, rd */
        cdm16_gen_stw_add(rs0, rs1, rd);
        return 2;

    case 0b111: /* STB rs0, rs1, rd */
        cdm16_gen_stb_add(rs0, rs1, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_01001(uint16_t insn)
{
    /* Encoding: 01001 alu_op(3) rs(3) rd(3) */
    unsigned alu_op = (insn >> 6) & 0b111;
    unsigned rs = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (alu_op) {
    case 0b000: /* BIT rs, rd */
        cdm16_gen_bit(rs, rd);
        return 2;

    case 0b110: /* CMP rs, rd */
        cdm16_gen_cmp(rs, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_01011(uint16_t insn)
{
    /* Encoding: 01011 alu_op(3) rs(3) rd(3) */
    unsigned alu_op = (insn >> 6) & 0b111;
    unsigned rs = (insn >> 3) & 0b111;
    unsigned rd = insn & 0b111;

    switch (alu_op) {
    case 0b000: /* NEG rs, rd */
        cdm16_gen_neg(rs, rd);
        return 2;

    case 0b001: /* NOT rs, rd */
        cdm16_gen_not(rs, rd);
        return 2;

    case 0b010: /* SXT rs, rd */
        cdm16_gen_sxt(rs, rd);
        return 2;

    case 0b011: /* SCL rs, rd */
        cdm16_gen_scl(rs, rd);
        return 2;

    default:
        return 0;
    }
}

static int decode_100(CPUCdM16State *env, DisasContextBase *db, uint16_t insn)
{
    /* Encoding: 100 op_type(4) imm9(9) */
    unsigned op_type = (insn >> 9) & 0xf;
    int32_t imm = insn & 0x1ff;

    (void)env;
    if (op_type == 3 || op_type == 5 || op_type == 7) {
        imm -= 512;
    }

    switch (op_type) {
    case 0: /* INT imm9 */
        cdm16_gen_exception((unsigned)imm, (db->pc_next + 2) & 0xffff);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 1: /* RESET imm9 */
        cdm16_gen_reset_imm9((uint16_t)imm, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    case 2: /* PUSH: nonnegative immediate */
    case 3: /* PUSH: negative immediate */
        cdm16_gen_push_imm9(imm, db->pc_next);
        return 2;

    case 4: /* ADDSP: nonnegative immediate */
    case 5: /* ADDSP: negative immediate */
        cdm16_gen_addsp_imm9(imm, db->pc_next);
        return 2;

    case 6: /* JSR: nonnegative immediate */
    case 7: /* JSR: negative immediate */
        cdm16_gen_jsr_imm9(imm, db->pc_next);
        db->is_jmp = DISAS_NORETURN;
        return 2;

    default:
        return 0;
    }
}

static int decode_group_000(CPUCdM16State *env, DisasContextBase *db,
                            uint16_t insn)
{
    switch (insn >> 12) {
    case 0b0000:
        switch (insn >> 11) {
        case 0b00000:
            return decode_00000(env, db, insn);

        case 0b00001:
            return decode_br_abs(env, db, insn);
        }
        break;

    case 0b0001:
        return decode_0001(insn);
    }

    return 0;
}

static int decode_group_010(CPUCdM16State *env, DisasContextBase *db,
                            uint16_t insn)
{
    switch (insn >> 11) {
    case 0b01000:
        return decode_01000(insn);

    case 0b01010:
        return decode_01010(insn);

    case 0b01011:
        return decode_01011(insn);

    case 0b01001:
        return decode_01001(insn);
    }

    return 0;
}

static int decode_group_101(CPUCdM16State *env, DisasContextBase *db,
                            uint16_t insn)
{
    switch (insn >> 12) {
    case 0b1011:
        return decode_1011(insn);
    case 0b1010:
        return decode_1010(insn);
    }

    return 0;
}

int cdm16_decode_instruction(CPUCdM16State *env, DisasContextBase *db,
                             uint16_t insn)
{
    (void)env;
    (void)db;

    switch (insn >> 13) {
    case 0b000:
        return decode_group_000(env, db, insn);

    case 0b001:
        return decode_001(env, db, insn);

    case 0b010:
        return decode_group_010(env, db, insn);

    case 0b011:
        return decode_011(insn);

    case 0b100:
        return decode_100(env, db, insn);

    case 0b101:
        return decode_group_101(env, db, insn);
    case 0b110:
    case 0b111:
        return decode_br_rel(db, insn);
    }

    return 0;
}
