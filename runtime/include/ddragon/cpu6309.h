#ifndef DDRAGON_CPU6309_H
#define DDRAGON_CPU6309_H

#include <stdbool.h>
#include <stdint.h>

/* MC6809 / HD6309 Condition Code bits */
#define CC_C 0x01u /* Carry */
#define CC_V 0x02u /* Overflow */
#define CC_Z 0x04u /* Zero */
#define CC_N 0x08u /* Negative */
#define CC_I 0x10u /* IRQ mask */
#define CC_H 0x20u /* Half-carry */
#define CC_F 0x40u /* FIRQ mask */
#define CC_E 0x80u /* Entire state saved */

typedef uint8_t (*DDReadFn)(void *ctx, uint16_t addr);
typedef void    (*DDWriteFn)(void *ctx, uint16_t addr, uint8_t val);

typedef struct {
    uint8_t  a, b;       /* 8-bit accumulators (D = A:B) */
    uint8_t  e, f;       /* HD6309 extra accumulators (W = E:F) */
    uint16_t x, y, u, s; /* Index & stack pointers */
    uint16_t pc;         /* Program counter */
    uint16_t v;          /* HD6309 V register */
    uint8_t  dp;         /* Direct page */
    uint8_t  cc;         /* Condition codes */
    uint8_t  md;         /* HD6309 mode register */

    uint64_t cycles;
    uint64_t insn_count;
    bool     irq_pending;
    bool     firq_pending;
    bool     nmi_pending;
    bool     halted;
    uint16_t last_unimpl_op;
    uint16_t last_unimpl_pc;

    DDReadFn  read8;
    DDWriteFn write8;
    void     *bus_ctx;
} DD6309;

static inline uint16_t dd_cpu_get_d(const DD6309 *c) {
    return (uint16_t)(((uint16_t)c->a << 8) | c->b);
}
static inline void dd_cpu_set_d(DD6309 *c, uint16_t v) {
    c->a = (uint8_t)(v >> 8);
    c->b = (uint8_t)(v & 0xFF);
}
static inline uint16_t dd_cpu_get_w(const DD6309 *c) {
    return (uint16_t)(((uint16_t)c->e << 8) | c->f);
}
static inline void dd_cpu_set_w(DD6309 *c, uint16_t v) {
    c->e = (uint8_t)(v >> 8);
    c->f = (uint8_t)(v & 0xFF);
}

void dd_cpu_init(DD6309 *cpu, DDReadFn read8, DDWriteFn write8, void *bus_ctx);
void dd_cpu_reset(DD6309 *cpu);
int  dd_cpu_step(DD6309 *cpu);
void dd_cpu_irq(DD6309 *cpu);
void dd_cpu_firq(DD6309 *cpu);
void dd_cpu_nmi(DD6309 *cpu);

#endif /* DDRAGON_CPU6309_H */
