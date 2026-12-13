
#include "qemu/osdep.h"

#include "accel/tcg/cpu-ops.h"
#include "cpu.h"
#include "qapi/error.h"

#include "qemu/log.h"
#include "qemu/qemu-print.h"

#include "accel/tcg/cpu-ops.h"
#include "exec/cputlb.h"
#include "exec/page-protection.h"
#include "exec/target_page.h"
#include "hw/core/sysemu-cpu-ops.h"

#include "accel/tcg/cpu-ldst.h"

#include "system/address-spaces.h"
#include "system/memory.h"

#include "exec/cpu-interrupt.h"
#include "hw/core/qdev.h"

static bool cdm16_enter_exception(CPUState *cs, unsigned exception)
{
    CPUCdM16State *env = cpu_env(cs);

    if (env->sp & 1) {
        return false;
    }

    uint32_t vector_addr = exception * 4;
    uint32_t old_sp = env->sp;
    uint32_t old_pc = env->pc & 0xffff;
    uint32_t old_ps = env->ps & 0xffff;

    env->sp = (env->sp - 2) & 0xffff;
    cpu_stw_le_data(env, env->sp, old_ps);

    env->sp = (env->sp - 2) & 0xffff;
    cpu_stw_le_data(env, env->sp, old_pc);

    uint32_t new_pc =
        cpu_lduw_le_mmuidx_ra(env, vector_addr, CDM16_MMU_CODE, 0);

    if (new_pc & 1) {
        /*
         * Restore SP so the double-fault handler uses the original stack top.
         */
        env->sp = old_sp;
        return false;
    }

    uint32_t new_ps =
        cpu_lduw_le_mmuidx_ra(env, vector_addr + 2, CDM16_MMU_CODE, 0);

    env->pc = new_pc;
    env->ps = new_ps;

    return true;
}

static void cdm16_cpu_do_interrupt(CPUState *cs)
{
    int exception = cs->exception_index;

    cs->exception_index = -1;

    if (cdm16_enter_exception(cs, exception)) {
        return;
    }

    if (exception != CDM16_EXCP_DOUBLE_FAULT) {
        fprintf(stderr, "CDM16: DOUBLE_FAULT after exception %d\n", exception);

        if (cdm16_enter_exception(cs, CDM16_EXCP_DOUBLE_FAULT)) {
            return;
        }
    }

    /* Halt if even double-fault entry fails. */
    fprintf(stderr, "CDM16: CRITICAL FAULT\n");

    cs->halted = 1;
}

static void cdm16_cpu_set_pc(CPUState *cs, vaddr value)
{
    CDM16CPU *cpu = CDM16_CPU(cs);

    cpu->env.pc = value & 0xffff;
}

static vaddr cdm16_cpu_get_pc(CPUState *cs)
{
    CDM16CPU *cpu = CDM16_CPU(cs);

    return cpu->env.pc & 0xffff;
}

static void cdm16_cpu_reset_hold(Object *obj, ResetType type)
{
    CPUState *cs = CPU(obj);
    CDM16CPU *cpu = CDM16_CPU(obj);
    CDM16CPUClass *ccc = CDM16_CPU_GET_CLASS(obj);
    CPUCdM16State *env = cpu_env(cs);

    if (ccc->parent_phases.hold) {
        ccc->parent_phases.hold(obj, type);
    }

    memset(env, 0, sizeof(*env));

    uint8_t vector[4];

    /* Use the word mapping if the UART shares the reset vector's bus. */
    AddressSpace *as = cpu->uart_attached && !cpu->harvard
                     ? cpu_get_address_space(cs, CDM16_AS_WORD)
                     : &address_space_memory;
    MemTxResult result =
        address_space_read(as, 0x0000,
                           MEMTXATTRS_UNSPECIFIED, vector, sizeof(vector));

    if (result == MEMTX_OK) {
        env->pc = (uint32_t)vector[0] | ((uint32_t)vector[1] << 8);
        env->ps = (uint32_t)vector[2] | ((uint32_t)vector[3] << 8);
    }
}

static void cdm16_cpu_realize(DeviceState *dev, Error **errp)
{
    CPUState *cs = CPU(dev);
    CDM16CPUClass *ccc = CDM16_CPU_GET_CLASS(dev);
    Error *local_err = NULL;

    cpu_common_realize(cs, &local_err);
    if (local_err != NULL) {
        error_propagate(errp, local_err);
        return;
    }

    qemu_init_vcpu(cs);
    cpu_reset(cs);

    ccc->parent_realize(dev, errp);
}

static void cdm16_cpu_dump_state(CPUState *cs, FILE *f, int flags)
{
    CPUCdM16State *env = cpu_env(cs);

    (void)flags;

    qemu_fprintf(f,
                 "PC=0x%04x SP=0x%04x PS=0x%04x "
                 "[I=%u C=%u V=%u Z=%u N=%u]\n",
                 (unsigned)env->pc, (unsigned)env->sp, (unsigned)env->ps,
                 (env->ps & CDM16_PSR_I) != 0, (env->ps & CDM16_PSR_C) != 0,
                 (env->ps & CDM16_PSR_V) != 0, (env->ps & CDM16_PSR_Z) != 0,
                 (env->ps & CDM16_PSR_N) != 0);

    qemu_fprintf(f, "r0=0x%04x r1=0x%04x r2=0x%04x r3=0x%04x\n",
                 (unsigned)env->regs[0], (unsigned)env->regs[1],
                 (unsigned)env->regs[2], (unsigned)env->regs[3]);

    qemu_fprintf(f, "r4=0x%04x r5=0x%04x r6=0x%04x r7(fp)=0x%04x\n",
                 (unsigned)env->regs[4], (unsigned)env->regs[5],
                 (unsigned)env->regs[6], (unsigned)env->regs[7]);
}

static void cdm16_cpu_set_irq_vector(void *opaque, int bit, int level)
{
    CDM16CPU *cpu = opaque;
    uint16_t mask = 1u << bit;

    if (level) {
        cpu->env.irq_vector |= mask;
    } else {
        cpu->env.irq_vector &= ~mask;
    }
}

static void cdm16_cpu_set_irq(void *opaque, int irq, int level)
{
    CDM16CPU *cpu = opaque;
    CPUState *cs = CPU(cpu);

    (void)irq;

    if (level) {
        /* An asserted request keeps its vector until IRQ is lowered. */
        if (cpu_test_interrupt(cs, CPU_INTERRUPT_HARD)) {
            return;
        }

        if (cpu->env.irq_vector < CDM16_IRQ_VECTOR_MIN ||
            cpu->env.irq_vector > CDM16_IRQ_VECTOR_MAX) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "CDM16: invalid external IRQ vector 0x%04x\n",
                          (unsigned)cpu->env.irq_vector);
            return;
        }

        cpu->env.pending_vector = cpu->env.irq_vector;
        cpu_interrupt(cs, CPU_INTERRUPT_HARD);
    } else {
        cpu_reset_interrupt(cs, CPU_INTERRUPT_HARD);
        cpu->env.pending_vector = 0;
    }
}

static void cdm16_cpu_initfn(Object *obj)
{
    qdev_init_gpio_in_named(DEVICE(obj), cdm16_cpu_set_irq_vector, "irq-vector",
                            CDM16_IRQ_VECTOR_BITS);
    qdev_init_gpio_in(DEVICE(obj), cdm16_cpu_set_irq, 1);
}

static TCGTBCPUState cdm16_get_tb_cpu_state(CPUState *cs)
{
    CPUCdM16State *env = cpu_env(cs);

    return (TCGTBCPUState){
        .pc = env->pc & 0xffff,
        .flags = 0,
    };
}

static int cdm16_cpu_mmu_index(CPUState *cs, bool ifetch)
{
    return ifetch ? CDM16_MMU_CODE : CDM16_MMU_DATA;
}

static bool cdm16_cpu_has_work(CPUState *cs)
{
    CPUCdM16State *env = cpu_env(cs);

    return cpu_test_interrupt(cs, CPU_INTERRUPT_HARD) &&
           (env->ps & CDM16_PSR_I) != 0;
}

static bool cdm16_cpu_exec_interrupt(CPUState *cs, int interrupt_request)
{
    CPUCdM16State *env = cpu_env(cs);

    if (!(interrupt_request & CPU_INTERRUPT_HARD)) {
        return false;
    }

    if (!(env->ps & CDM16_PSR_I)) {
        return false;
    }

    /* For an external IRQ, PC already points to the next instruction. */
    cs->exception_index = env->pending_vector;
    cdm16_cpu_do_interrupt(cs);

    /* The device deasserts the IRQ line after acknowledgement. */
    return true;
}

static vaddr cdm16_cpu_pointer_wrap(CPUState *cs, int mmu_idx, vaddr result,
                                    vaddr base)
{
    (void)cs;
    (void)mmu_idx;
    (void)base;

    return (uint16_t)result & 0xffff;
}

static bool cdm16_cpu_tlb_fill(CPUState *cs, vaddr addr, int size,
                               MMUAccessType access_type, int mmu_idx,
                               bool probe, uintptr_t retaddr)
{
    CDM16CPU *cpu = CDM16_CPU(cs);

    vaddr vpage = addr & TARGET_PAGE_MASK;
    hwaddr ppage = (addr & 0xffff) & TARGET_PAGE_MASK;

    int prot = PAGE_READ | PAGE_WRITE | PAGE_EXEC;
    MemTxAttrs attrs = MEMTXATTRS_UNSPECIFIED;

    if (cpu->harvard) {
        if (mmu_idx == CDM16_MMU_DATA || mmu_idx == CDM16_MMU_DATA_BYTE) {
            ppage += 0x10000;
            prot = PAGE_READ | PAGE_WRITE;
        } else {
            prot = PAGE_READ | PAGE_EXEC;
        }
    }

    if (cpu->uart_attached &&
        (mmu_idx == CDM16_MMU_DATA ||
         (mmu_idx == CDM16_MMU_CODE && !cpu->harvard))) {
        attrs = (MemTxAttrs) { .memory = true };
    }

    tlb_set_page_with_attrs(cs, vpage, ppage, attrs, prot, mmu_idx,
                            TARGET_PAGE_SIZE);

    return true;
}

static bool cdm16_cpu_translate_for_debug(CPUState *cs, vaddr addr,
                                         TranslateForDebugResult *result) {
    CDM16CPU *cpu = CDM16_CPU(cs);

    /* Debug accesses use the data bank in Harvard mode. */
    result->physaddr = (addr & 0xffff) + (cpu->harvard ? 0x10000 : 0);
    result->attrs = MEMTXATTRS_UNSPECIFIED;
    result->attrs.debug = 1;
    result->lg_page_size = TARGET_PAGE_BITS;

    return true;
}

static int cdm16_asidx_from_attrs(CPUState *cs, MemTxAttrs attrs)
{
    return attrs.memory ? CDM16_AS_WORD : CDM16_AS_MEMORY;
}

static const SysemuCPUOps cdm16_sysemu_ops = {
    .asidx_from_attrs = cdm16_asidx_from_attrs,
    .has_work = cdm16_cpu_has_work,
    .translate_for_debug = cdm16_cpu_translate_for_debug,
};

static void cdm16_restore_state_to_opc(CPUState *cs,
                                      const TranslationBlock *tb,
                                      const uint64_t *data) {
    CPUCdM16State *env = cpu_env(cs);

    /* Resume at the instruction that caused the MMIO access. */
    env->pc = data[0] & 0xffff;
}

static const TCGCPUOps cdm16_tcg_ops = {
    .guest_default_memory_order = TCG_MO_ALL,
    .mttcg_supported = false,

    .initialize = cdm16_translate_init,
    .translate_code = cdm16_translate_code,
    .get_tb_cpu_state = cdm16_get_tb_cpu_state,
    .restore_state_to_opc = cdm16_restore_state_to_opc,

    .mmu_index = cdm16_cpu_mmu_index,
    .tlb_fill = cdm16_cpu_tlb_fill,
    .pointer_wrap = cdm16_cpu_pointer_wrap,

    .do_interrupt = cdm16_cpu_do_interrupt,
    .cpu_exec_interrupt = cdm16_cpu_exec_interrupt,
    .cpu_exec_reset = cpu_reset,
};

static void cdm16_cpu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    CPUClass *cc = CPU_CLASS(klass);
    CDM16CPUClass *ccc = CDM16_CPU_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    device_class_set_parent_realize(dc, cdm16_cpu_realize,
                                    &ccc->parent_realize);

    resettable_class_set_parent_phases(rc, NULL, cdm16_cpu_reset_hold, NULL,
                                       &ccc->parent_phases);

    cc->set_pc = cdm16_cpu_set_pc;
    cc->get_pc = cdm16_cpu_get_pc;
    cc->dump_state = cdm16_cpu_dump_state;
    cc->max_as = CDM16_AS_WORD;

    cc->sysemu_ops = &cdm16_sysemu_ops;
    cc->tcg_ops = &cdm16_tcg_ops;
}

static const TypeInfo cdm16_cpu_type_info = {
    .name = TYPE_CDM16_CPU,
    .parent = TYPE_CPU,

    .instance_size = sizeof(CDM16CPU),
    .instance_align = __alignof(CDM16CPU),

    .class_size = sizeof(CDM16CPUClass),
    .class_init = cdm16_cpu_class_init,
    .instance_init = cdm16_cpu_initfn,
};

static void cdm16_cpu_register_types(void)
{
    type_register_static(&cdm16_cpu_type_info);
}

type_init(cdm16_cpu_register_types)
