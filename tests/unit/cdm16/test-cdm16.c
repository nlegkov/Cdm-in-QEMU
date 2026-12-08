#include "qemu/osdep.h"
#include "accel/tcg/cpu-ops.h"
#include "cpu.h"
#include "exec/translation-block.h"
#include "hw/core/qdev.h"
#include "hw/core/resettable.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "translate.h"

static void test_get_pc(void)
{
    g_autoptr(Object) obj = object_new(TYPE_CDM16_CPU);
    CPUState *cs = CPU(obj);

    CDM16_CPU(obj)->env.pc = 0x12345;
    g_assert_cmphex(CPU_GET_CLASS(cs)->get_pc(cs), ==, 0x2345);
}

static void test_odd_stack_pointer(void)
{
    g_autoptr(Object) obj = object_new(TYPE_CDM16_CPU);
    CPUState *cs = CPU(obj);
    CPUCdM16State *env = cpu_env(cs);

    env->pc = 0x200;
    env->sp = 0x101;
    env->ps = 0x8008;
    cs->exception_index = CDM16_EXCP_INVALID_INSN;

    CPU_GET_CLASS(cs)->tcg_ops->do_interrupt(cs);

    g_assert_true(cs->halted);
    g_assert_cmpint(cs->exception_index, ==, -1);
    g_assert_cmphex(env->pc, ==, 0x200);
    g_assert_cmphex(env->sp, ==, 0x101);
    g_assert_cmphex(env->ps, ==, 0x8008);
}

static void test_reset_without_parent_hold(void)
{
    g_autoptr(Object) obj = object_new(TYPE_CDM16_CPU);
    ResettableClass *rc = RESETTABLE_GET_CLASS(obj);
    CPUCdM16State *env = cpu_env(CPU(obj));

    env->regs[0] = 0xffff;
    env->sp = 0x200;
    rc->phases.hold(obj, RESET_TYPE_COLD);

    g_assert_cmphex(env->regs[0], ==, 0);
    g_assert_cmphex(env->sp, ==, 0);
    g_assert_cmphex(env->pc, ==, 0x1234);
    g_assert_cmphex(env->ps, ==, 0x8008);
}

static void test_realize_failure(void)
{
    g_autoptr(Object) obj = object_new(TYPE_CDM16_CPU);
    Error *err = NULL;

    DEVICE_GET_CLASS(obj)->realize(DEVICE(obj), &err);

    g_assert_nonnull(err);
    g_assert_cmpstr(error_get_pretty(err), ==, "mock CPU realization failed");
    error_free(err);
}

static void test_invalid_register(void)
{
    if (g_test_subprocess()) {
        cdm16_tcg_reg(CDM16_NUM_REGS);
        return;
    }

    g_test_trap_subprocess(NULL, 0, 0);
    g_test_trap_assert_failed();
    g_test_trap_assert_stderr("*cdm16_tcg_reg*reg < CDM16_NUM_REGS*");
}

static void test_invalid_tb_stop(void)
{
    if (g_test_subprocess()) {
        g_autoptr(Object) obj = object_new(TYPE_CDM16_CPU);
        TranslationBlock tb = { 0 };
        int max_insns = 1;

        cdm16_translate_code(CPU(obj), &tb, &max_insns, 0, NULL);
        return;
    }

    g_test_trap_subprocess(NULL, 0, 0);
    g_test_trap_assert_failed();
    g_test_trap_assert_stderr(
        "*cdm16_tr_tb_stop*db->is_jmp == DISAS_TOO_MANY*");
}

typedef struct ShiftCase {
    void (*generate)(unsigned rs, unsigned rd, int32_t count);
    const char *function;
    int32_t count;
} ShiftCase;

static void test_invalid_shift(const void *opaque)
{
    const ShiftCase *test = opaque;

    if (g_test_subprocess()) {
        test->generate(0, 1, test->count);
        return;
    }

    g_autofree char *message = g_strdup_printf(
        "*%s*shift_val >= 1 && shift_val <= 8*", test->function);
    g_test_trap_subprocess(NULL, 0, 0);
    g_test_trap_assert_failed();
    g_test_trap_assert_stderr(message);
}

#define SHIFT_CASE(name, count) \
    { cdm16_gen_ ## name, "cdm16_gen_" #name, (count) }

static const ShiftCase shifts[] = {
    SHIFT_CASE(shl, 0), SHIFT_CASE(shl, 9),
    SHIFT_CASE(shr, 0), SHIFT_CASE(shr, 9),
    SHIFT_CASE(shra, 0), SHIFT_CASE(shra, 9),
    SHIFT_CASE(rol, 0), SHIFT_CASE(rol, 9),
    SHIFT_CASE(ror, 0), SHIFT_CASE(ror, 9),
    SHIFT_CASE(rcl, 0), SHIFT_CASE(rcl, 9),
    SHIFT_CASE(rcr, 0), SHIFT_CASE(rcr, 9),
};

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    module_call_init(MODULE_INIT_QOM);

    g_test_add_func("/cdm16/cpu/get-pc", test_get_pc);
    g_test_add_func("/cdm16/cpu/odd-stack-pointer", test_odd_stack_pointer);
    g_test_add_func("/cdm16/cpu/reset-without-parent-hold",
                    test_reset_without_parent_hold);
    g_test_add_func("/cdm16/cpu/realize-failure", test_realize_failure);
    g_test_add_func("/cdm16/translate/invalid-register", test_invalid_register);
    g_test_add_func("/cdm16/translate/invalid-tb-stop", test_invalid_tb_stop);

    for (size_t i = 0; i < ARRAY_SIZE(shifts); i++) {
        const ShiftCase *test = &shifts[i];
        g_autofree char *path = g_strdup_printf("/cdm16/shift/%s/%d",
                                              test->function, test->count);
        g_test_add_data_func(path, test, test_invalid_shift);
    }

    return g_test_run();
}
