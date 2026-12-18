#ifndef DDRAGON_CPU63701_H
#define DDRAGON_CPU63701_H

#include <stdbool.h>
#include <stdint.h>
#include "ddragon/cpu6309.h" /* Reuse DDReadFn / DDWriteFn */

/* M6800 / M6801 / HD63701 Condition Code bits (upper two bits always 1) */
#define M6801_C 0x01u
#define M6801_V 0x02u
#define M6801_Z 0x04u
#define M6801_N 0x08u
#define M6801_I 0x10u
#define M6801_H 0x20u

typedef struct {
    uint8_t  a, b;
    uint16_t x, sp, pc;
    uint8_t  cc;

    uint64_t cycles;
    uint64_t insn_count;
    bool     reset_line;   /* true while held in reset */
    bool     nmi_pending;
    bool     irq_pending;
    bool     sleeping;
    uint8_t  last_unimpl_op;
    uint16_t last_unimpl_pc;

    DDReadFn  read8;
    DDWriteFn write8;
    void     *bus_ctx;
} DD63701;

void dd_sub_init(DD63701 *cpu, DDReadFn read8, DDWriteFn write8, void *bus_ctx);
void dd_sub_reset(DD63701 *cpu);
int  dd_sub_step(DD63701 *cpu);
void dd_sub_nmi(DD63701 *cpu);
void dd_sub_irq(DD63701 *cpu);

#endif /* DDRAGON_CPU63701_H */
