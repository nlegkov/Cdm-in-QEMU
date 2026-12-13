#ifndef CDM16_CPU_H
#define CDM16_CPU_H

#include "cpu-qom.h"

#ifdef CONFIG_USER_ONLY
#error "CdM-16 supports only system emulation"
#endif

#define CDM16_NUM_REGS 8

#define CDM16_PSR_N (1u << 0)
#define CDM16_PSR_Z (1u << 1)
#define CDM16_PSR_V (1u << 2)
#define CDM16_PSR_C (1u << 3)
#define CDM16_PSR_I (1u << 15)

#define CDM16_FP_REG 7

#define CDM16_MMU_CODE 0
#define CDM16_MMU_DATA 1
#define CDM16_MMU_CODE_BYTE 2
#define CDM16_MMU_DATA_BYTE 3

enum {
    CDM16_AS_MEMORY,
    CDM16_AS_WORD,
};

#define CDM16_EXCP_INT 0x1000
#define CDM16_EXCP_IRQ 0x1001

/* Four bytes per vector in the 64 KiB code address space. */
#define CDM16_IRQ_VECTOR_BITS 16
#define CDM16_IRQ_VECTOR_MIN 5
#define CDM16_IRQ_VECTOR_MAX 0x3fff

typedef enum {
    CDM16_EXCP_UNALIGNED_SP = 1,
    CDM16_EXCP_UNALIGNED_PC = 2,
    CDM16_EXCP_INVALID_INSN = 3,
    CDM16_EXCP_DOUBLE_FAULT = 4,
} CdM16Exception;

/* The 16-bit architectural registers are held in 32-bit TCG values. */
typedef struct CPUArchState {
    uint32_t regs[CDM16_NUM_REGS];

    uint32_t sp;
    uint32_t pc;
    uint32_t ps;

    uint16_t irq_vector;       /* External irq-vector GPIO bus. */
    uint16_t pending_vector;   /* Latched when IRQ is asserted. */
} CPUCdM16State;

struct ArchCPU {
    CPUState parent_obj;
    CPUCdM16State env;

    bool harvard;
    bool uart_attached;
    uint16_t uart_flags_addr;
    uint16_t uart_data_addr;
};

struct CDM16CPUClass {
    CPUClass parent_class;

    DeviceRealize parent_realize;
    ResettablePhases parent_phases;
};

void cdm16_translate_init(void);

void cdm16_translate_code(CPUState *cs,
                          TranslationBlock *tb,
                          int *max_insns,
                          vaddr pc,
                          void *host_pc);

#define CPU_RESOLVING_TYPE TYPE_CDM16_CPU

#endif
