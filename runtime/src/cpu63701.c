#include "ddragon/cpu63701.h"
#include <string.h>

static inline uint8_t rd8(DD63701 *c, uint16_t a) { return c->read8(c->bus_ctx, a); }
static inline void wr8(DD63701 *c, uint16_t a, uint8_t v) { c->write8(c->bus_ctx, a, v); }
static inline uint16_t rd16(DD63701 *c, uint16_t a) {
    return (uint16_t)(((uint16_t)rd8(c, a) << 8) | rd8(c, (uint16_t)(a + 1)));
}
static inline void wr16(DD63701 *c, uint16_t a, uint16_t v) {
    wr8(c, a, (uint8_t)(v >> 8));
    wr8(c, (uint16_t)(a + 1), (uint8_t)(v & 0xFF));
}
static inline uint8_t fetch8(DD63701 *c) { return rd8(c, c->pc++); }
static inline uint16_t fetch16(DD63701 *c) {
    uint16_t hi = fetch8(c);
    uint16_t lo = fetch8(c);
    return (uint16_t)((hi << 8) | lo);
}
static inline void push8(DD63701 *c, uint8_t v) { wr8(c, c->sp--, v); }
static inline uint8_t pull8(DD63701 *c) { return rd8(c, ++c->sp); }
static inline void push16(DD63701 *c, uint16_t v) { push8(c, (uint8_t)(v & 0xFF)); push8(c, (uint8_t)(v >> 8)); }
static inline uint16_t pull16(DD63701 *c) { uint16_t hi = pull8(c); uint16_t lo = pull8(c); return (uint16_t)((hi << 8) | lo); }

static inline uint16_t get_d(const DD63701 *c) { return (uint16_t)(((uint16_t)c->a << 8) | c->b); }
static inline void set_d(DD63701 *c, uint16_t v) { c->a = (uint8_t)(v >> 8); c->b = (uint8_t)(v & 0xFF); }

static inline void set_nz8(DD63701 *c, uint8_t v) {
    c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V);
    if (v == 0) c->cc |= M6801_Z;
    if (v & 0x80) c->cc |= M6801_N;
}
static inline void set_nz16(DD63701 *c, uint16_t v) {
    c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V);
    if (v == 0) c->cc |= M6801_Z;
    if (v & 0x8000) c->cc |= M6801_N;
}

static uint8_t add8(DD63701 *c, uint8_t a, uint8_t b, uint8_t cy) {
    uint16_t r = (uint16_t)a + b + cy;
    c->cc &= (uint8_t)~(M6801_H | M6801_N | M6801_Z | M6801_V | M6801_C);
    if (((a ^ b ^ r) & 0x10) != 0) c->cc |= M6801_H;
    if (r & 0x100) c->cc |= M6801_C;
    if (((a ^ r) & (b ^ r) & 0x80) != 0) c->cc |= M6801_V;
    uint8_t res = (uint8_t)r;
    if (res == 0) c->cc |= M6801_Z;
    if (res & 0x80) c->cc |= M6801_N;
    return res;
}

static uint8_t sub8(DD63701 *c, uint8_t a, uint8_t b, uint8_t bw) {
    uint16_t r = (uint16_t)a - b - bw;
    c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
    if (r & 0x100) c->cc |= M6801_C;
    if (((a ^ b) & (a ^ r) & 0x80) != 0) c->cc |= M6801_V;
    uint8_t res = (uint8_t)r;
    if (res == 0) c->cc |= M6801_Z;
    if (res & 0x80) c->cc |= M6801_N;
    return res;
}

static uint16_t add16(DD63701 *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + b;
    c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
    if (r & 0x10000) c->cc |= M6801_C;
    if (((a ^ r) & (b ^ r) & 0x8000) != 0) c->cc |= M6801_V;
    uint16_t res = (uint16_t)r;
    if (res == 0) c->cc |= M6801_Z;
    if (res & 0x8000) c->cc |= M6801_N;
    return res;
}

static uint16_t sub16(DD63701 *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - b;
    c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
    if (r & 0x10000) c->cc |= M6801_C;
    if (((a ^ b) & (a ^ r) & 0x8000) != 0) c->cc |= M6801_V;
    uint16_t res = (uint16_t)r;
    if (res == 0) c->cc |= M6801_Z;
    if (res & 0x8000) c->cc |= M6801_N;
    return res;
}

static uint8_t rmw8(DD63701 *c, uint8_t lo, uint8_t v) {
    switch (lo) {
        case 0x0: return sub8(c, 0, v, 0); /* NEG */
        case 0x3: { uint8_t r = (uint8_t)~v; set_nz8(c, r); c->cc |= M6801_C; return r; } /* COM */
        case 0x4: { /* LSR */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v & 1) c->cc |= M6801_C | M6801_V;
            uint8_t r = (uint8_t)(v >> 1);
            if (r == 0) c->cc |= M6801_Z;
            return r;
        }
        case 0x6: { /* ROR */
            uint8_t oc = (c->cc & M6801_C) ? 0x80u : 0u;
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v & 1) c->cc |= M6801_C;
            uint8_t r = (uint8_t)((v >> 1) | oc);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            if (((c->cc & M6801_N) != 0) ^ ((c->cc & M6801_C) != 0)) c->cc |= M6801_V;
            return r;
        }
        case 0x7: { /* ASR */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v & 1) c->cc |= M6801_C;
            uint8_t r = (uint8_t)((int8_t)v >> 1);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            if (((c->cc & M6801_N) != 0) ^ ((c->cc & M6801_C) != 0)) c->cc |= M6801_V;
            return r;
        }
        case 0x8: { /* ASL */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v & 0x80) c->cc |= M6801_C;
            uint8_t r = (uint8_t)(v << 1);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            if (((c->cc & M6801_N) != 0) ^ ((c->cc & M6801_C) != 0)) c->cc |= M6801_V;
            return r;
        }
        case 0x9: { /* ROL */
            uint8_t oc = (c->cc & M6801_C) ? 1u : 0u;
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v & 0x80) c->cc |= M6801_C;
            uint8_t r = (uint8_t)((v << 1) | oc);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            if (((c->cc & M6801_N) != 0) ^ ((c->cc & M6801_C) != 0)) c->cc |= M6801_V;
            return r;
        }
        case 0xA: { /* DEC */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V);
            if (v == 0x80) c->cc |= M6801_V;
            uint8_t r = (uint8_t)(v - 1);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            return r;
        }
        case 0xC: { /* INC */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V);
            if (v == 0x7F) c->cc |= M6801_V;
            uint8_t r = (uint8_t)(v + 1);
            if (r == 0) c->cc |= M6801_Z;
            if (r & 0x80) c->cc |= M6801_N;
            return r;
        }
        case 0xD: { /* TST */
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (v == 0) c->cc |= M6801_Z;
            if (v & 0x80) c->cc |= M6801_N;
            return v;
        }
        case 0xF: { /* CLR */
            c->cc &= (uint8_t)~(M6801_N | M6801_V | M6801_C);
            c->cc |= M6801_Z;
            return 0;
        }
        default: return v;
    }
}

static bool cond6801(const DD63701 *c, uint8_t code) {
    bool N = (c->cc & M6801_N) != 0;
    bool Z = (c->cc & M6801_Z) != 0;
    bool V = (c->cc & M6801_V) != 0;
    bool C = (c->cc & M6801_C) != 0;
    switch (code & 0x0F) {
        case 0x0: return true;
        case 0x1: return false;
        case 0x2: return !C && !Z;
        case 0x3: return C || Z;
        case 0x4: return !C;
        case 0x5: return C;
        case 0x6: return !Z;
        case 0x7: return Z;
        case 0x8: return !V;
        case 0x9: return V;
        case 0xA: return !N;
        case 0xB: return N;
        case 0xC: return N == V;
        case 0xD: return N != V;
        case 0xE: return !Z && (N == V);
        case 0xF: return Z || (N != V);
        default:  return false;
    }
}

static void take_irq(DD63701 *c, uint16_t vec) {
    c->sleeping = false;
    push16(c, c->pc);
    push16(c, c->x);
    push8(c, c->a);
    push8(c, c->b);
    push8(c, (uint8_t)(c->cc | 0xC0u));
    c->cc |= M6801_I;
    c->pc = rd16(c, vec);
}

void dd_sub_init(DD63701 *cpu, DDReadFn read8, DDWriteFn write8, void *bus_ctx) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->read8 = read8;
    cpu->write8 = write8;
    cpu->bus_ctx = bus_ctx;
}

void dd_sub_reset(DD63701 *cpu) {
    cpu->a = cpu->b = 0;
    cpu->x = cpu->sp = 0;
    cpu->cc = 0xC0u | M6801_I;
    cpu->nmi_pending = false;
    cpu->irq_pending = false;
    cpu->sleeping = false;
    cpu->cycles = 0;
    cpu->insn_count = 0;
    cpu->last_unimpl_op = 0;
    cpu->last_unimpl_pc = 0;
    cpu->pc = rd16(cpu, 0xFFFE);
}

void dd_sub_nmi(DD63701 *cpu) { cpu->nmi_pending = true; }
void dd_sub_irq(DD63701 *cpu) { cpu->irq_pending = true; }

int dd_sub_step(DD63701 *c) {
    if (c->reset_line) return 4;

    if (c->nmi_pending) {
        c->nmi_pending = false;
        take_irq(c, 0xFFFC);
        c->cycles += 12;
        return 12;
    }
    if (c->irq_pending && (c->cc & M6801_I) == 0) {
        c->irq_pending = false;
        take_irq(c, 0xFFF8);
        c->cycles += 12;
        return 12;
    }
    if (c->sleeping) {
        c->cycles += 4;
        return 4;
    }

    uint16_t start_pc = c->pc;
    uint8_t op = fetch8(c);
    int cyc = 2;
    c->insn_count++;

    /* Branches 0x20..0x2F */
    if (op >= 0x20 && op <= 0x2F) {
        int8_t d = (int8_t)fetch8(c);
        if (cond6801(c, op & 0x0F)) c->pc = (uint16_t)(c->pc + d);
        c->cycles += 3;
        return 3;
    }

    /* Inherent A (0x40..0x4F) and B (0x50..0x5F) */
    if (op >= 0x40 && op <= 0x5F) {
        uint8_t *reg = (op < 0x50) ? &c->a : &c->b;
        uint8_t lo = op & 0x0F;
        uint8_t r = rmw8(c, lo, *reg);
        if (lo != 0xD) *reg = r;
        c->cycles += 2;
        return 2;
    }

    /* Indexed (0x60..0x6F) and Extended (0x70..0x7F) RMW + JMP + HD6301 bit ops */
    if (op >= 0x60 && op <= 0x7F) {
        bool idx = (op < 0x70);
        uint8_t lo = op & 0x0F;
        if (lo == 0x1 || lo == 0x2 || lo == 0x5 || lo == 0xB) {
            /* HD6301 AIM / OIM / EIM / TIM */
            uint8_t imm = fetch8(c);
            uint16_t ea = idx ? (uint16_t)(c->x + fetch8(c)) : (uint16_t)fetch8(c);
            uint8_t v = rd8(c, ea);
            uint8_t r = (lo == 0x1 || lo == 0xB) ? (uint8_t)(v & imm)
                      : (lo == 0x2) ? (uint8_t)(v | imm)
                                    : (uint8_t)(v ^ imm);
            set_nz8(c, r);
            if (lo != 0xB) wr8(c, ea, r);
            c->cycles += 6;
            return 6;
        }
        uint16_t ea = idx ? (uint16_t)(c->x + fetch8(c)) : fetch16(c);
        if (lo == 0xE) {
            c->pc = ea;
            cyc = 3;
        } else {
            uint8_t v = rd8(c, ea);
            uint8_t r = rmw8(c, lo, v);
            if (lo != 0xD) wr8(c, ea, r);
            cyc = 6;
        }
        c->cycles += (uint64_t)cyc;
        return cyc;
    }

    /* ALU / Load / Store (0x80..0xFF) */
    if (op >= 0x80) {
        int mode = (op >> 4) & 3; /* 0=imm, 1=dir, 2=idx, 3=ext */
        bool is_b = (op >= 0xC0);
        uint8_t lo = op & 0x0F;
        uint16_t ea = 0;
        if (mode == 1) ea = fetch8(c);
        else if (mode == 2) ea = (uint16_t)(c->x + fetch8(c));
        else if (mode == 3) ea = fetch16(c);

        if (!is_b) {
            switch (lo) {
                case 0x0: c->a = sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0x1: sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0x2: c->a = sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), (c->cc & M6801_C) ? 1 : 0); cyc = 3; break;
                case 0x3: set_d(c, sub16(c, get_d(c), mode ? rd16(c, ea) : fetch16(c))); cyc = 5; break;
                case 0x4: c->a &= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 3; break;
                case 0x5: set_nz8(c, (uint8_t)(c->a & (mode ? rd8(c, ea) : fetch8(c)))); cyc = 3; break;
                case 0x6: c->a = mode ? rd8(c, ea) : fetch8(c); set_nz8(c, c->a); cyc = 3; break;
                case 0x7: if (mode) { wr8(c, ea, c->a); set_nz8(c, c->a); } cyc = 4; break;
                case 0x8: c->a ^= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 3; break;
                case 0x9: c->a = add8(c, c->a, mode ? rd8(c, ea) : fetch8(c), (c->cc & M6801_C) ? 1 : 0); cyc = 3; break;
                case 0xA: c->a |= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 3; break;
                case 0xB: c->a = add8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0xC: sub16(c, c->x, mode ? rd16(c, ea) : fetch16(c)); cyc = 5; break; /* CPX */
                case 0xD:
                    if (mode == 0) { int8_t d = (int8_t)fetch8(c); push16(c, c->pc); c->pc = (uint16_t)(c->pc + d); cyc = 6; } /* BSR */
                    else { push16(c, c->pc); c->pc = ea; cyc = 6; } /* JSR */
                    break;
                case 0xE: c->sp = mode ? rd16(c, ea) : fetch16(c); set_nz16(c, c->sp); cyc = 4; break; /* LDS */
                case 0xF: if (mode) { wr16(c, ea, c->sp); set_nz16(c, c->sp); } cyc = 5; break; /* STS */
            }
        } else {
            switch (lo) {
                case 0x0: c->b = sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0x1: sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0x2: c->b = sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), (c->cc & M6801_C) ? 1 : 0); cyc = 3; break;
                case 0x3: set_d(c, add16(c, get_d(c), mode ? rd16(c, ea) : fetch16(c))); cyc = 5; break; /* ADDD */
                case 0x4: c->b &= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 3; break;
                case 0x5: set_nz8(c, (uint8_t)(c->b & (mode ? rd8(c, ea) : fetch8(c)))); cyc = 3; break;
                case 0x6: c->b = mode ? rd8(c, ea) : fetch8(c); set_nz8(c, c->b); cyc = 3; break;
                case 0x7: if (mode) { wr8(c, ea, c->b); set_nz8(c, c->b); } cyc = 4; break;
                case 0x8: c->b ^= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 3; break;
                case 0x9: c->b = add8(c, c->b, mode ? rd8(c, ea) : fetch8(c), (c->cc & M6801_C) ? 1 : 0); cyc = 3; break;
                case 0xA: c->b |= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 3; break;
                case 0xB: c->b = add8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 3; break;
                case 0xC: set_d(c, mode ? rd16(c, ea) : fetch16(c)); set_nz16(c, get_d(c)); cyc = 4; break; /* LDD */
                case 0xD: if (mode) { wr16(c, ea, get_d(c)); set_nz16(c, get_d(c)); } cyc = 5; break; /* STD */
                case 0xE: c->x = mode ? rd16(c, ea) : fetch16(c); set_nz16(c, c->x); cyc = 4; break; /* LDX */
                case 0xF: if (mode) { wr16(c, ea, c->x); set_nz16(c, c->x); } cyc = 5; break; /* STX */
            }
        }
        c->cycles += (uint64_t)cyc;
        return cyc;
    }

    /* Inherent opcodes 0x00..0x1F, 0x30..0x3F */
    switch (op) {
        case 0x01: cyc = 2; break; /* NOP */
        case 0x04: { /* LSRD */
            uint16_t d = get_d(c);
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (d & 1) c->cc |= M6801_C | M6801_V;
            d >>= 1;
            set_d(c, d);
            if (d == 0) c->cc |= M6801_Z;
            cyc = 3;
            break;
        }
        case 0x05: { /* ASLD */
            uint16_t d = get_d(c);
            c->cc &= (uint8_t)~(M6801_N | M6801_Z | M6801_V | M6801_C);
            if (d & 0x8000) c->cc |= M6801_C;
            d <<= 1;
            set_d(c, d);
            if (d == 0) c->cc |= M6801_Z;
            if (d & 0x8000) c->cc |= M6801_N;
            if (((c->cc & M6801_N) != 0) ^ ((c->cc & M6801_C) != 0)) c->cc |= M6801_V;
            cyc = 3;
            break;
        }
        case 0x06: c->cc = (uint8_t)(c->a | 0xC0u); break; /* TAP */
        case 0x07: c->a = (uint8_t)(c->cc | 0xC0u); break; /* TPA */
        case 0x08: c->x++; c->cc = (uint8_t)((c->cc & ~M6801_Z) | (c->x == 0 ? M6801_Z : 0)); cyc = 3; break; /* INX */
        case 0x09: c->x--; c->cc = (uint8_t)((c->cc & ~M6801_Z) | (c->x == 0 ? M6801_Z : 0)); cyc = 3; break; /* DEX */
        case 0x0A: c->cc &= (uint8_t)~M6801_V; break; /* CLV */
        case 0x0B: c->cc |= M6801_V; break;           /* SEV */
        case 0x0C: c->cc &= (uint8_t)~M6801_C; break; /* CLC */
        case 0x0D: c->cc |= M6801_C; break;           /* SEC */
        case 0x0E: c->cc &= (uint8_t)~M6801_I; break; /* CLI */
        case 0x0F: c->cc |= M6801_I; break;           /* SEI */
        case 0x10: c->a = sub8(c, c->a, c->b, 0); break; /* SBA */
        case 0x11: sub8(c, c->a, c->b, 0); break;        /* CBA */
        case 0x16: c->b = c->a; set_nz8(c, c->b); break; /* TAB */
        case 0x17: c->a = c->b; set_nz8(c, c->a); break; /* TBA */
        case 0x18: { uint16_t d = get_d(c); set_d(c, c->x); c->x = d; cyc = 3; break; } /* XGDX */
        case 0x19: { /* DAA */
            uint16_t t = c->a;
            uint8_t lo = t & 0x0F, hi = (t >> 4) & 0x0F, corr = 0;
            if ((c->cc & M6801_H) || lo > 9) corr |= 0x06;
            if ((c->cc & M6801_C) || hi > 9 || (hi > 8 && lo > 9)) corr |= 0x60;
            t += corr;
            if (t & 0x100) c->cc |= M6801_C;
            c->a = (uint8_t)t;
            set_nz8(c, c->a);
            break;
        }
        case 0x1A: c->sleeping = true; cyc = 4; break; /* SLP */
        case 0x1B: c->a = add8(c, c->a, c->b, 0); break; /* ABA */
        case 0x30: c->x = (uint16_t)(c->sp + 1); cyc = 3; break; /* TSX */
        case 0x31: c->sp++; cyc = 3; break; /* INS */
        case 0x32: c->a = pull8(c); cyc = 4; break; /* PULA */
        case 0x33: c->b = pull8(c); cyc = 4; break; /* PULB */
        case 0x34: c->sp--; cyc = 3; break; /* DES */
        case 0x35: c->sp = (uint16_t)(c->x - 1); cyc = 3; break; /* TXS */
        case 0x36: push8(c, c->a); cyc = 3; break; /* PSHA */
        case 0x37: push8(c, c->b); cyc = 3; break; /* PSHB */
        case 0x38: c->x = pull16(c); cyc = 5; break; /* PULX */
        case 0x39: c->pc = pull16(c); cyc = 5; break; /* RTS */
        case 0x3A: c->x = (uint16_t)(c->x + c->b); cyc = 3; break; /* ABX */
        case 0x3B: /* RTI */
            c->cc = (uint8_t)(pull8(c) | 0xC0u);
            c->b  = pull8(c);
            c->a  = pull8(c);
            c->x  = pull16(c);
            c->pc = pull16(c);
            cyc = 10;
            break;
        case 0x3C: push16(c, c->x); cyc = 4; break; /* PSHX */
        case 0x3D: { /* MUL */
            uint16_t r = (uint16_t)c->a * (uint16_t)c->b;
            set_d(c, r);
            c->cc = (uint8_t)((c->cc & ~M6801_C) | ((r & 0x80) ? M6801_C : 0));
            cyc = 10;
            break;
        }
        case 0x3E: c->sleeping = true; cyc = 9; break; /* WAI */
        case 0x3F: take_irq(c, 0xFFFA); cyc = 12; break; /* SWI */
        default:
            c->last_unimpl_op = op;
            c->last_unimpl_pc = start_pc;
            break;
    }

    c->cycles += (uint64_t)cyc;
    return cyc;
}
