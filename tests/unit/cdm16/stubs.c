#include "qemu/osdep.h"
#include "accel/tcg/cpu-ldst-common.h"
#include "cpu.h"
#include "decode.h"
#include "exec/cputlb.h"
#include "exec/helper-proto.h"
#include "exec/translator.h"
#include "hw/core/qdev.h"
#include "hw/core/resettable.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "system/address-spaces.h"
#include "system/memory.h"
#include "tcg/tcg-op.h"
#include "translate.h"

static void mock_cpu_class_init(ObjectClass *oc, const void *data)
{
    RESETTABLE_CLASS(oc)->phases.hold = NULL;
}

static const TypeInfo mock_cpu_type = {
    .name = TYPE_CPU,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(CPUState),
    .class_size = sizeof(CPUClass),
    .class_init = mock_cpu_class_init,
    .abstract = true,
};

static void mock_cpu_register_types(void)
{
    type_register_static(&mock_cpu_type);
}

type_init(mock_cpu_register_types)

bool cpu_common_realize(CPUState *cpu, Error **errp)
{
    error_setg(errp, "mock CPU realization failed");
    return false;
}

AddressSpace address_space_memory;
static MemoryRegion reset_region;

MemTxResult address_space_read_full(const AddressSpace *as, hwaddr addr,
                                    MemTxAttrs attrs, void *buf, hwaddr len)
{
    static const uint8_t reset_vector[] = { 0x34, 0x12, 0x08, 0x80 };

    g_assert_true(as == &address_space_memory);
    g_assert_cmphex(addr, ==, 0);
    g_assert_cmpuint(len, ==, sizeof(reset_vector));
    memcpy(buf, reset_vector, sizeof(reset_vector));
    return MEMTX_OK;
}

MemoryRegion *flatview_translate(FlatView *fv, hwaddr addr, hwaddr *xlat,
                                 hwaddr *len, bool is_write, MemTxAttrs attrs)
{
    g_assert_false(is_write);
    *xlat = addr;
    return &reset_region;
}

MemTxResult flatview_read_continue(FlatView *fv, hwaddr addr, MemTxAttrs attrs,
                                    void *buf, hwaddr len, hwaddr addr1,
                                    hwaddr l, MemoryRegion *mr)
{
    return address_space_read_full(&address_space_memory, addr, attrs,
                                   buf, len);
}

__thread TCGContext *tcg_ctx;
TCGv_env tcg_env;

TCGv_i32 tcg_temp_new_i32(void)
{
    static TCGTemp temp;

    /* The shift guard runs after allocating temps and before emitting IR. */
    return (TCGv_i32)&temp;
}

void translator_loop(CPUState *cpu, TranslationBlock *tb, int *max_insns,
                     vaddr pc, void *host_pc, const TranslatorOps *ops,
                     DisasContextBase *db, TCGType addr_type)
{
    db->is_jmp = DISAS_TARGET_0;
    ops->tb_stop(db, cpu);
}

/* No CPU memory access, vCPU startup or code emission is expected. */
#define UNEXPECTED(ret, name, ...) \
    ret name(__VA_ARGS__)          \
    {                              \
        g_error("Unexpected call to %s", __func__); \
    }

UNEXPECTED(void, cpu_reset, CPUState *cpu)
UNEXPECTED(void, qemu_init_vcpu, CPUState *cpu)
UNEXPECTED(void, cpu_interrupt, CPUState *cpu, int mask)
UNEXPECTED(void, cpu_reset_interrupt, CPUState *cpu, int mask)
UNEXPECTED(uint16_t, cpu_ldw_mmu,
           CPUArchState *env, vaddr addr, MemOpIdx oi, uintptr_t ra)
UNEXPECTED(void, cpu_stw_mmu,
           CPUArchState *env, vaddr addr, uint16_t val, MemOpIdx oi,
           uintptr_t ra)
UNEXPECTED(void, tlb_set_page_with_attrs,
           CPUState *cpu, vaddr addr, hwaddr paddr, MemTxAttrs attrs,
           int prot, int mmu_idx, vaddr size)
UNEXPECTED(AddressSpace *, cpu_get_address_space, CPUState *cpu, int asidx)
UNEXPECTED(void *, qemu_map_ram_ptr, RAMBlock *ram_block, ram_addr_t addr)
UNEXPECTED(void, qemu_ram_move, void *dst, const void *src, size_t n)
UNEXPECTED(int, cdm16_decode_instruction,
           CPUCdM16State *env, DisasContextBase *db, uint16_t insn)
UNEXPECTED(uint16_t, translator_lduw_end,
           CPUArchState *env, DisasContextBase *db, vaddr pc, MemOp endian)
UNEXPECTED(void, cdm16_gen_flags_shift, TCGv_i32 result, TCGv_i32 carry)
UNEXPECTED(void, HELPER(halt), CPUCdM16State *env)
UNEXPECTED(void, HELPER(cdm16_raise_exception),
           CPUCdM16State *env, uint32_t excp)
UNEXPECTED(void, HELPER(cdm16_wait), CPUCdM16State *env)
UNEXPECTED(TCGLabel *, gen_new_label, void)
UNEXPECTED(void, gen_set_label, TCGLabel *label)
UNEXPECTED(void, tcg_gen_br, TCGLabel *label)
UNEXPECTED(void, tcg_gen_qemu_ld_chk_i32,
           TCGv_i32 v, TCGTemp *a, unsigned i, MemOp m, TCGType t)
UNEXPECTED(void, tcg_gen_qemu_st_chk_i32,
           TCGv_i32 v, TCGTemp *a, unsigned i, MemOp m, TCGType t)
UNEXPECTED(TCGOp *, tcg_emit_op, TCGOpcode opc, unsigned nargs)
UNEXPECTED(TCGv_i32, tcg_constant_i32, int32_t val)
UNEXPECTED(TCGv_i32, tcg_global_mem_new_i32,
           TCGv_ptr reg, intptr_t off, const char *name)
UNEXPECTED(void, tcg_gen_exit_tb, const TranslationBlock *tb, unsigned idx)
UNEXPECTED(void, tcg_gen_call1,
           void *func, TCGHelperInfo *info, TCGTemp *ret, TCGTemp *a)
UNEXPECTED(void, tcg_gen_call2,
           void *func, TCGHelperInfo *info, TCGTemp *ret, TCGTemp *a,
           TCGTemp *b)
UNEXPECTED(void, tcg_gen_mov_i32, TCGv_i32 dst, TCGv_i32 src)
UNEXPECTED(void, tcg_gen_movi_i32, TCGv_i32 dst, int32_t value)
UNEXPECTED(void, tcg_gen_ext16s_i32, TCGv_i32 dst, TCGv_i32 src)
UNEXPECTED(void, tcg_gen_andi_i32, TCGv_i32 dst, TCGv_i32 src, int32_t value)
UNEXPECTED(void, tcg_gen_shli_i32, TCGv_i32 dst, TCGv_i32 src, int32_t value)
UNEXPECTED(void, tcg_gen_shri_i32, TCGv_i32 dst, TCGv_i32 src, int32_t value)
UNEXPECTED(void, tcg_gen_sari_i32, TCGv_i32 dst, TCGv_i32 src, int32_t value)
UNEXPECTED(void, tcg_gen_or_i32, TCGv_i32 dst, TCGv_i32 a, TCGv_i32 b)
UNEXPECTED(void, tcg_gen_brcondi_i32,
           TCGCond cond, TCGv_i32 a, int32_t b, TCGLabel *label)
