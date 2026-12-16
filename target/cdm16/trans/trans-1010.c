#include "qemu/osdep.h"

#include "tcg/tcg-op.h"
#include "translate.h"
#include "cpu.h"

static void cdm16_gen_load(TCGv_i32 addr, unsigned rd, MemOp op, int mmu_idx)
{
    TCGv_i32 dst = cdm16_tcg_reg(rd);

    if (op == MO_LEUW) {
        cdm16_gen_read_word(dst, addr, mmu_idx);
    } else {
        tcg_gen_qemu_ld_i32(dst, addr, mmu_idx, op);
    }

    if (op == MO_SB) {
        tcg_gen_andi_i32(dst, dst, 0xffff);
    }
}

static void cdm16_gen_store(TCGv_i32 addr, unsigned rd, MemOp op)
{
    if (op == MO_LEUW) {
        cdm16_gen_write_word(cdm16_tcg_reg(rd), addr);
    } else {
        tcg_gen_qemu_st_i32(cdm16_tcg_reg(rd), addr, CDM16_MMU_DATA_BYTE, op);
    }
}

void cdm16_gen_ldw_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_LEUW, CDM16_MMU_DATA);
}

void cdm16_gen_ldb_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_UB, CDM16_MMU_DATA_BYTE);
}

void cdm16_gen_ldsb_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_SB, CDM16_MMU_DATA_BYTE);
}

void cdm16_gen_stw_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_store(addr, rd, MO_LEUW);
}

void cdm16_gen_stb_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_store(addr, rd, MO_UB);
}

void cdm16_gen_lcw_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_LEUW, CDM16_MMU_CODE);
}

void cdm16_gen_lcb_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_UB, CDM16_MMU_CODE_BYTE);
}

void cdm16_gen_lcsb_add(unsigned rs1, unsigned rs2, unsigned rd)
{
    TCGv_i32 addr = tcg_temp_new_i32();

    tcg_gen_add_i32(addr, cdm16_tcg_reg(rs1), cdm16_tcg_reg(rs2));
    tcg_gen_andi_i32(addr, addr, 0xffff);
    cdm16_gen_load(addr, rd, MO_SB, CDM16_MMU_CODE_BYTE);
}
