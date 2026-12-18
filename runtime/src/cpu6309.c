#include "ddragon/cpu6309.h"
#include <string.h>

static inline uint8_t rd8(DD6309 *c, uint16_t addr) {
    return c->read8(c->bus_ctx, addr);
}
static inline void wr8(DD6309 *c, uint16_t addr, uint8_t v) {
    c->write8(c->bus_ctx, addr, v);
}
static inline uint16_t rd16(DD6309 *c, uint16_t addr) {
    uint16_t hi = rd8(c, addr);
    uint16_t lo = rd8(c, (uint16_t)(addr + 1));
    return (uint16_t)((hi << 8) | lo);
}
static inline void wr16(DD6309 *c, uint16_t addr, uint16_t v) {
    wr8(c, addr, (uint8_t)(v >> 8));
    wr8(c, (uint16_t)(addr + 1), (uint8_t)(v & 0xFF));
}
static inline uint8_t fetch8(DD6309 *c) {
    return rd8(c, c->pc++);
}
static inline uint16_t fetch16(DD6309 *c) {
    uint16_t hi = fetch8(c);
    uint16_t lo = fetch8(c);
    return (uint16_t)((hi << 8) | lo);
}

static inline void push_s8(DD6309 *c, uint8_t v) { wr8(c, --c->s, v); }
static inline uint8_t pull_s8(DD6309 *c) { return rd8(c, c->s++); }
static inline void push_s16(DD6309 *c, uint16_t v) { push_s8(c, (uint8_t)(v & 0xFF)); push_s8(c, (uint8_t)(v >> 8)); }
static inline uint16_t pull_s16(DD6309 *c) { uint16_t hi = pull_s8(c); uint16_t lo = pull_s8(c); return (uint16_t)((hi << 8) | lo); }

static inline void push_u8(DD6309 *c, uint8_t v) { wr8(c, --c->u, v); }
static inline uint8_t pull_u8(DD6309 *c) { return rd8(c, c->u++); }
static inline void push_u16(DD6309 *c, uint16_t v) { push_u8(c, (uint8_t)(v & 0xFF)); push_u8(c, (uint8_t)(v >> 8)); }
static inline uint16_t pull_u16(DD6309 *c) { uint16_t hi = pull_u8(c); uint16_t lo = pull_u8(c); return (uint16_t)((hi << 8) | lo); }

static inline void set_nz8(DD6309 *c, uint8_t v) {
    c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V);
    if (v == 0) c->cc |= CC_Z;
    if (v & 0x80) c->cc |= CC_N;
}
static inline void set_nz16(DD6309 *c, uint16_t v) {
    c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V);
    if (v == 0) c->cc |= CC_Z;
    if (v & 0x8000) c->cc |= CC_N;
}

static uint8_t alu_add8(DD6309 *c, uint8_t a, uint8_t b, uint8_t carry) {
    uint16_t r = (uint16_t)a + (uint16_t)b + carry;
    c->cc &= (uint8_t)~(CC_H | CC_N | CC_Z | CC_V | CC_C);
    if (((a ^ b ^ r) & 0x10) != 0) c->cc |= CC_H;
    if (r & 0x100) c->cc |= CC_C;
    if (((a ^ r) & (b ^ r) & 0x80) != 0) c->cc |= CC_V;
    uint8_t res = (uint8_t)r;
    if (res == 0) c->cc |= CC_Z;
    if (res & 0x80) c->cc |= CC_N;
    return res;
}

static uint8_t alu_sub8(DD6309 *c, uint8_t a, uint8_t b, uint8_t borrow) {
    uint16_t r = (uint16_t)a - (uint16_t)b - borrow;
    c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x100) c->cc |= CC_C;
    if (((a ^ b) & (a ^ r) & 0x80) != 0) c->cc |= CC_V;
    uint8_t res = (uint8_t)r;
    if (res == 0) c->cc |= CC_Z;
    if (res & 0x80) c->cc |= CC_N;
    return res;
}

static uint16_t alu_add16(DD6309 *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a + (uint32_t)b;
    c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x10000) c->cc |= CC_C;
    if (((a ^ r) & (b ^ r) & 0x8000) != 0) c->cc |= CC_V;
    uint16_t res = (uint16_t)r;
    if (res == 0) c->cc |= CC_Z;
    if (res & 0x8000) c->cc |= CC_N;
    return res;
}

static uint16_t alu_sub16(DD6309 *c, uint16_t a, uint16_t b) {
    uint32_t r = (uint32_t)a - (uint32_t)b;
    c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V | CC_C);
    if (r & 0x10000) c->cc |= CC_C;
    if (((a ^ b) & (a ^ r) & 0x8000) != 0) c->cc |= CC_V;
    uint16_t res = (uint16_t)r;
    if (res == 0) c->cc |= CC_Z;
    if (res & 0x8000) c->cc |= CC_N;
    return res;
}

static uint16_t *idx_reg_ptr(DD6309 *c, int rr) {
    switch (rr & 3) {
        case 0: return &c->x;
        case 1: return &c->y;
        case 2: return &c->u;
        default: return &c->s;
    }
}

static uint16_t ea_direct(DD6309 *c) {
    return (uint16_t)(((uint16_t)c->dp << 8) | fetch8(c));
}

static uint16_t ea_indexed(DD6309 *c) {
    uint8_t pb = fetch8(c);
    uint16_t *r = idx_reg_ptr(c, (pb >> 5) & 3);
    if ((pb & 0x80) == 0) {
        int8_t off = (int8_t)((pb & 0x10) ? (pb | 0xE0) : (pb & 0x1F));
        return (uint16_t)(*r + off);
    }
    bool ind = (pb & 0x10) != 0;
    uint16_t ea = 0;
    switch (pb & 0x0F) {
        case 0x0: ea = *r; (*r)++; break;
        case 0x1: ea = *r; (*r) += 2; break;
        case 0x2: (*r)--; ea = *r; break;
        case 0x3: (*r) -= 2; ea = *r; break;
        case 0x4: ea = *r; break;
        case 0x5: ea = (uint16_t)(*r + (int8_t)c->b); break;
        case 0x6: ea = (uint16_t)(*r + (int8_t)c->a); break;
        case 0x8: { int8_t d8 = (int8_t)fetch8(c); ea = (uint16_t)(*r + d8); break; }
        case 0x9: { int16_t d16 = (int16_t)fetch16(c); ea = (uint16_t)(*r + d16); break; }
        case 0xB: ea = (uint16_t)(*r + (int16_t)dd_cpu_get_d(c)); break;
        case 0xC: { int8_t d8 = (int8_t)fetch8(c); ea = (uint16_t)(c->pc + d8); break; }
        case 0xD: { int16_t d16 = (int16_t)fetch16(c); ea = (uint16_t)(c->pc + d16); break; }
        case 0xF: ea = fetch16(c); break;
        default:  ea = *r; break;
    }
    if (ind) ea = rd16(c, ea);
    return ea;
}

static bool cond_met(const DD6309 *c, uint8_t cc_code) {
    bool N = (c->cc & CC_N) != 0;
    bool Z = (c->cc & CC_Z) != 0;
    bool V = (c->cc & CC_V) != 0;
    bool C = (c->cc & CC_C) != 0;
    switch (cc_code & 0x0F) {
        case 0x0: return true;               /* BRA */
        case 0x1: return false;              /* BRN */
        case 0x2: return !C && !Z;           /* BHI */
        case 0x3: return C || Z;             /* BLS */
        case 0x4: return !C;                 /* BCC / BHS */
        case 0x5: return C;                  /* BCS / BLO */
        case 0x6: return !Z;                 /* BNE */
        case 0x7: return Z;                  /* BEQ */
        case 0x8: return !V;                 /* BVC */
        case 0x9: return V;                  /* BVS */
        case 0xA: return !N;                 /* BPL */
        case 0xB: return N;                  /* BMI */
        case 0xC: return N == V;             /* BGE */
        case 0xD: return N != V;             /* BLT */
        case 0xE: return !Z && (N == V);     /* BGT */
        case 0xF: return Z || (N != V);      /* BLE */
        default:  return false;
    }
}

static uint16_t read_tfr_reg(const DD6309 *c, int code) {
    switch (code & 0x0F) {
        case 0x0: return dd_cpu_get_d(c);
        case 0x1: return c->x;
        case 0x2: return c->y;
        case 0x3: return c->u;
        case 0x4: return c->s;
        case 0x5: return c->pc;
        case 0x6: return dd_cpu_get_w(c);
        case 0x7: return c->v;
        case 0x8: return (uint16_t)(0xFF00u | c->a);
        case 0x9: return (uint16_t)(0xFF00u | c->b);
        case 0xA: return (uint16_t)(0xFF00u | c->cc);
        case 0xB: return (uint16_t)(0xFF00u | c->dp);
        case 0xE: return (uint16_t)(0xFF00u | c->e);
        case 0xF: return (uint16_t)(0xFF00u | c->f);
        default:  return 0xFFFFu;
    }
}

static void write_tfr_reg(DD6309 *c, int code, uint16_t v) {
    switch (code & 0x0F) {
        case 0x0: dd_cpu_set_d(c, v); break;
        case 0x1: c->x = v; break;
        case 0x2: c->y = v; break;
        case 0x3: c->u = v; break;
        case 0x4: c->s = v; break;
        case 0x5: c->pc = v; break;
        case 0x6: dd_cpu_set_w(c, v); break;
        case 0x7: c->v = v; break;
        case 0x8: c->a = (uint8_t)v; break;
        case 0x9: c->b = (uint8_t)v; break;
        case 0xA: c->cc = (uint8_t)v; break;
        case 0xB: c->dp = (uint8_t)v; break;
        case 0xE: c->e = (uint8_t)v; break;
        case 0xF: c->f = (uint8_t)v; break;
        default:  break;
    }
}

static uint8_t exec_rmw(DD6309 *c, uint8_t low, uint8_t v) {
    switch (low) {
        case 0x0: { /* NEG */
            uint8_t r = alu_sub8(c, 0, v, 0);
            return r;
        }
        case 0x3: { /* COM */
            uint8_t r = (uint8_t)(~v);
            set_nz8(c, r);
            c->cc |= CC_C;
            return r;
        }
        case 0x4: { /* LSR */
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_C);
            if (v & 1) c->cc |= CC_C;
            uint8_t r = (uint8_t)(v >> 1);
            if (r == 0) c->cc |= CC_Z;
            return r;
        }
        case 0x6: { /* ROR */
            uint8_t old_c = (c->cc & CC_C) ? 0x80u : 0u;
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_C);
            if (v & 1) c->cc |= CC_C;
            uint8_t r = (uint8_t)((v >> 1) | old_c);
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0x7: { /* ASR */
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_C);
            if (v & 1) c->cc |= CC_C;
            uint8_t r = (uint8_t)((int8_t)v >> 1);
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0x8: { /* ASL / LSL */
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V | CC_C);
            if (v & 0x80) c->cc |= CC_C;
            uint8_t r = (uint8_t)(v << 1);
            if (((v ^ r) & 0x80) != 0) c->cc |= CC_V;
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0x9: { /* ROL */
            uint8_t old_c = (c->cc & CC_C) ? 1u : 0u;
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V | CC_C);
            if (v & 0x80) c->cc |= CC_C;
            uint8_t r = (uint8_t)((v << 1) | old_c);
            if (((v ^ r) & 0x80) != 0) c->cc |= CC_V;
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0xA: { /* DEC */
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V);
            if (v == 0x80) c->cc |= CC_V;
            uint8_t r = (uint8_t)(v - 1);
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0xC: { /* INC */
            c->cc &= (uint8_t)~(CC_N | CC_Z | CC_V);
            if (v == 0x7F) c->cc |= CC_V;
            uint8_t r = (uint8_t)(v + 1);
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_N;
            return r;
        }
        case 0xD: { /* TST */
            set_nz8(c, v);
            return v;
        }
        case 0xF: { /* CLR */
            c->cc &= (uint8_t)~(CC_N | CC_V | CC_C);
            c->cc |= CC_Z;
            return 0;
        }
        default:
            return v;
    }
}

static void enter_interrupt(DD6309 *c, uint16_t vec, bool entire, uint8_t mask_bits) {
    if (entire) {
        c->cc |= CC_E;
        push_s16(c, c->pc);
        push_s16(c, c->u);
        push_s16(c, c->y);
        push_s16(c, c->x);
        push_s8(c, c->dp);
        push_s8(c, c->b);
        push_s8(c, c->a);
        push_s8(c, c->cc);
    } else {
        c->cc &= (uint8_t)~CC_E;
        push_s16(c, c->pc);
        push_s8(c, c->cc);
    }
    c->cc |= mask_bits;
    c->pc = rd16(c, vec);
}

void dd_cpu_init(DD6309 *cpu, DDReadFn read8, DDWriteFn write8, void *bus_ctx) {
    memset(cpu, 0, sizeof(*cpu));
    cpu->read8 = read8;
    cpu->write8 = write8;
    cpu->bus_ctx = bus_ctx;
}

void dd_cpu_reset(DD6309 *cpu) {
    cpu->a = cpu->b = cpu->e = cpu->f = 0;
    cpu->x = cpu->y = cpu->u = cpu->s = 0;
    cpu->dp = 0;
    cpu->md = 0;
    cpu->v = 0;
    cpu->cc = CC_I | CC_F;
    cpu->irq_pending = false;
    cpu->firq_pending = false;
    cpu->nmi_pending = false;
    cpu->halted = false;
    cpu->cycles = 0;
    cpu->insn_count = 0;
    cpu->last_unimpl_op = 0;
    cpu->last_unimpl_pc = 0;
    cpu->pc = rd16(cpu, 0xFFFE);
}

void dd_cpu_irq(DD6309 *cpu)  { cpu->irq_pending = true; }
void dd_cpu_firq(DD6309 *cpu) { cpu->firq_pending = true; }
void dd_cpu_nmi(DD6309 *cpu)  { cpu->nmi_pending = true; }

static int exec_page10(DD6309 *c, uint16_t start_pc) {
    uint8_t op = fetch8(c);
    /* Long conditional branches 0x10 0x21..0x2F */
    if (op >= 0x21 && op <= 0x2F) {
        int16_t disp = (int16_t)fetch16(c);
        if (cond_met(c, op & 0x0F)) {
            c->pc = (uint16_t)(c->pc + disp);
            return 6;
        }
        return 5;
    }
    switch (op) {
        case 0x3F: enter_interrupt(c, 0xFFF4, true, 0); return 20; /* SWI2 */
        case 0x83: alu_sub16(c, dd_cpu_get_d(c), fetch16(c)); return 5; /* CMPD # */
        case 0x93: alu_sub16(c, dd_cpu_get_d(c), rd16(c, ea_direct(c))); return 7;
        case 0xA3: alu_sub16(c, dd_cpu_get_d(c), rd16(c, ea_indexed(c))); return 7;
        case 0xB3: alu_sub16(c, dd_cpu_get_d(c), rd16(c, fetch16(c))); return 8;
        case 0x8C: alu_sub16(c, c->y, fetch16(c)); return 5; /* CMPY # */
        case 0x9C: alu_sub16(c, c->y, rd16(c, ea_direct(c))); return 7;
        case 0xAC: alu_sub16(c, c->y, rd16(c, ea_indexed(c))); return 7;
        case 0xBC: alu_sub16(c, c->y, rd16(c, fetch16(c))); return 8;
        case 0x8E: c->y = fetch16(c); set_nz16(c, c->y); return 4; /* LDY # */
        case 0x9E: c->y = rd16(c, ea_direct(c)); set_nz16(c, c->y); return 6;
        case 0xAE: c->y = rd16(c, ea_indexed(c)); set_nz16(c, c->y); return 6;
        case 0xBE: c->y = rd16(c, fetch16(c)); set_nz16(c, c->y); return 7;
        case 0x9F: wr16(c, ea_direct(c), c->y); set_nz16(c, c->y); return 6; /* STY */
        case 0xAF: wr16(c, ea_indexed(c), c->y); set_nz16(c, c->y); return 6;
        case 0xBF: wr16(c, fetch16(c), c->y); set_nz16(c, c->y); return 7;
        case 0xCE: c->s = fetch16(c); set_nz16(c, c->s); return 4; /* LDS # */
        case 0xDE: c->s = rd16(c, ea_direct(c)); set_nz16(c, c->s); return 6;
        case 0xEE: c->s = rd16(c, ea_indexed(c)); set_nz16(c, c->s); return 6;
        case 0xFE: c->s = rd16(c, fetch16(c)); set_nz16(c, c->s); return 7;
        case 0xDF: wr16(c, ea_direct(c), c->s); set_nz16(c, c->s); return 6; /* STS */
        case 0xEF: wr16(c, ea_indexed(c), c->s); set_nz16(c, c->s); return 6;
        case 0xFF: wr16(c, fetch16(c), c->s); set_nz16(c, c->s); return 7;
        default:
            c->last_unimpl_op = (uint16_t)(0x1000u | op);
            c->last_unimpl_pc = start_pc;
            return 4;
    }
}

static int exec_page11(DD6309 *c, uint16_t start_pc) {
    uint8_t op = fetch8(c);
    switch (op) {
        case 0x3D: c->md = fetch8(c); return 5; /* HD6309 LDMD # */
        case 0x3F: enter_interrupt(c, 0xFFF2, true, 0); return 20; /* SWI3 */
        case 0x83: alu_sub16(c, c->u, fetch16(c)); return 5; /* CMPU # */
        case 0x93: alu_sub16(c, c->u, rd16(c, ea_direct(c))); return 7;
        case 0xA3: alu_sub16(c, c->u, rd16(c, ea_indexed(c))); return 7;
        case 0xB3: alu_sub16(c, c->u, rd16(c, fetch16(c))); return 8;
        case 0x8C: alu_sub16(c, c->s, fetch16(c)); return 5; /* CMPS # */
        case 0x9C: alu_sub16(c, c->s, rd16(c, ea_direct(c))); return 7;
        case 0xAC: alu_sub16(c, c->s, rd16(c, ea_indexed(c))); return 7;
        case 0xBC: alu_sub16(c, c->s, rd16(c, fetch16(c))); return 8;
        default:
            c->last_unimpl_op = (uint16_t)(0x1100u | op);
            c->last_unimpl_pc = start_pc;
            return 4;
    }
}

int dd_cpu_step(DD6309 *c) {
    if (c->nmi_pending) {
        c->nmi_pending = false;
        enter_interrupt(c, 0xFFFC, true, CC_I | CC_F);
        c->cycles += 19;
        return 19;
    }
    if (c->firq_pending && (c->cc & CC_F) == 0) {
        c->firq_pending = false;
        enter_interrupt(c, 0xFFF6, false, CC_I | CC_F);
        c->cycles += 10;
        return 10;
    }
    if (c->irq_pending && (c->cc & CC_I) == 0) {
        c->irq_pending = false;
        enter_interrupt(c, 0xFFF8, true, CC_I);
        c->cycles += 19;
        return 19;
    }

    uint16_t start_pc = c->pc;
    uint8_t op = fetch8(c);
    int cyc = 2;
    c->insn_count++;

    /* Direct (0x00..0x0F), Indexed (0x60..0x6F), Extended (0x70..0x7F) RMW + JMP */
    if ((op < 0x10) || (op >= 0x60 && op <= 0x7F)) {
        uint8_t lo = op & 0x0F;
        uint16_t ea = (op < 0x10) ? ea_direct(c) : ((op < 0x70) ? ea_indexed(c) : fetch16(c));
        if (lo == 0xE) { /* JMP */
            c->pc = ea;
            cyc = 3;
        } else {
            uint8_t v = rd8(c, ea);
            uint8_t r = exec_rmw(c, lo, v);
            if (lo != 0xD) wr8(c, ea, r);
            cyc = 6;
        }
        c->cycles += (uint64_t)cyc;
        return cyc;
    }

    /* Inherent A (0x40..0x4F) and B (0x50..0x5F) */
    if (op >= 0x40 && op <= 0x5F) {
        uint8_t *reg = (op < 0x50) ? &c->a : &c->b;
        uint8_t lo = op & 0x0F;
        uint8_t r = exec_rmw(c, lo, *reg);
        if (lo != 0xD) *reg = r;
        c->cycles += 2;
        return 2;
    }

    /* Short branches 0x20..0x2F */
    if (op >= 0x20 && op <= 0x2F) {
        int8_t disp = (int8_t)fetch8(c);
        if (cond_met(c, op & 0x0F)) c->pc = (uint16_t)(c->pc + disp);
        c->cycles += 3;
        return 3;
    }

    /* Main ALU / Load / Store groups (0x80..0xFF) */
    if (op >= 0x80) {
        int mode = (op >> 4) & 3; /* 0=imm, 1=dir, 2=idx, 3=ext */
        bool is_b = (op >= 0xC0);
        uint8_t lo = op & 0x0F;
        uint16_t ea = 0;
        if (mode == 1) ea = ea_direct(c);
        else if (mode == 2) ea = ea_indexed(c);
        else if (mode == 3) ea = fetch16(c);

        if (!is_b) {
            switch (lo) {
                case 0x0: c->a = alu_sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0x1: alu_sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0x2: c->a = alu_sub8(c, c->a, mode ? rd8(c, ea) : fetch8(c), (c->cc & CC_C) ? 1 : 0); cyc = 4; break;
                case 0x3: dd_cpu_set_d(c, alu_sub16(c, dd_cpu_get_d(c), mode ? rd16(c, ea) : fetch16(c))); cyc = 6; break;
                case 0x4: c->a &= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 4; break;
                case 0x5: set_nz8(c, (uint8_t)(c->a & (mode ? rd8(c, ea) : fetch8(c)))); cyc = 4; break;
                case 0x6: c->a = mode ? rd8(c, ea) : fetch8(c); set_nz8(c, c->a); cyc = 4; break;
                case 0x7: if (mode) { wr8(c, ea, c->a); set_nz8(c, c->a); } cyc = 4; break;
                case 0x8: c->a ^= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 4; break;
                case 0x9: c->a = alu_add8(c, c->a, mode ? rd8(c, ea) : fetch8(c), (c->cc & CC_C) ? 1 : 0); cyc = 4; break;
                case 0xA: c->a |= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->a); cyc = 4; break;
                case 0xB: c->a = alu_add8(c, c->a, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0xC: alu_sub16(c, c->x, mode ? rd16(c, ea) : fetch16(c)); cyc = 6; break;
                case 0xD:
                    if (mode == 0) { /* BSR */
                        int8_t d = (int8_t)fetch8(c);
                        push_s16(c, c->pc);
                        c->pc = (uint16_t)(c->pc + d);
                        cyc = 7;
                    } else { /* JSR */
                        push_s16(c, c->pc);
                        c->pc = ea;
                        cyc = 7;
                    }
                    break;
                case 0xE: c->x = mode ? rd16(c, ea) : fetch16(c); set_nz16(c, c->x); cyc = 5; break;
                case 0xF: if (mode) { wr16(c, ea, c->x); set_nz16(c, c->x); } cyc = 5; break;
            }
        } else {
            switch (lo) {
                case 0x0: c->b = alu_sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0x1: alu_sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0x2: c->b = alu_sub8(c, c->b, mode ? rd8(c, ea) : fetch8(c), (c->cc & CC_C) ? 1 : 0); cyc = 4; break;
                case 0x3: dd_cpu_set_d(c, alu_add16(c, dd_cpu_get_d(c), mode ? rd16(c, ea) : fetch16(c))); cyc = 6; break;
                case 0x4: c->b &= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 4; break;
                case 0x5: set_nz8(c, (uint8_t)(c->b & (mode ? rd8(c, ea) : fetch8(c)))); cyc = 4; break;
                case 0x6: c->b = mode ? rd8(c, ea) : fetch8(c); set_nz8(c, c->b); cyc = 4; break;
                case 0x7: if (mode) { wr8(c, ea, c->b); set_nz8(c, c->b); } cyc = 4; break;
                case 0x8: c->b ^= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 4; break;
                case 0x9: c->b = alu_add8(c, c->b, mode ? rd8(c, ea) : fetch8(c), (c->cc & CC_C) ? 1 : 0); cyc = 4; break;
                case 0xA: c->b |= (mode ? rd8(c, ea) : fetch8(c)); set_nz8(c, c->b); cyc = 4; break;
                case 0xB: c->b = alu_add8(c, c->b, mode ? rd8(c, ea) : fetch8(c), 0); cyc = 4; break;
                case 0xC: dd_cpu_set_d(c, mode ? rd16(c, ea) : fetch16(c)); set_nz16(c, dd_cpu_get_d(c)); cyc = 5; break;
                case 0xD: if (mode) { wr16(c, ea, dd_cpu_get_d(c)); set_nz16(c, dd_cpu_get_d(c)); } cyc = 5; break;
                case 0xE: c->u = mode ? rd16(c, ea) : fetch16(c); set_nz16(c, c->u); cyc = 5; break;
                case 0xF: if (mode) { wr16(c, ea, c->u); set_nz16(c, c->u); } cyc = 5; break;
            }
        }
        c->cycles += (uint64_t)cyc;
        return cyc;
    }

    /* Remaining page-1 opcodes: 0x10..0x1F, 0x30..0x3F */
    switch (op) {
        case 0x10: cyc = exec_page10(c, start_pc); break;
        case 0x11: cyc = exec_page11(c, start_pc); break;
        case 0x12: cyc = 2; break; /* NOP */
        case 0x13: cyc = 4; break; /* SYNC */
        case 0x16: { int16_t d = (int16_t)fetch16(c); c->pc = (uint16_t)(c->pc + d); cyc = 5; break; } /* LBRA */
        case 0x17: { int16_t d = (int16_t)fetch16(c); push_s16(c, c->pc); c->pc = (uint16_t)(c->pc + d); cyc = 9; break; } /* LBSR */
        case 0x19: { /* DAA */
            uint16_t t = c->a;
            uint8_t lo = t & 0x0F;
            uint8_t hi = (t >> 4) & 0x0F;
            uint8_t corr = 0;
            if ((c->cc & CC_H) || lo > 9) corr |= 0x06;
            if ((c->cc & CC_C) || hi > 9 || (hi > 8 && lo > 9)) corr |= 0x60;
            t += corr;
            if (t & 0x100) c->cc |= CC_C;
            c->a = (uint8_t)t;
            set_nz8(c, c->a);
            cyc = 2;
            break;
        }
        case 0x1A: c->cc |= fetch8(c); cyc = 3; break; /* ORCC */
        case 0x1C: c->cc &= fetch8(c); cyc = 3; break; /* ANDCC */
        case 0x1D: /* SEX */
            c->a = (c->b & 0x80) ? 0xFF : 0x00;
            set_nz16(c, dd_cpu_get_d(c));
            cyc = 2;
            break;
        case 0x1E: { /* EXG */
            uint8_t pb = fetch8(c);
            uint16_t v1 = read_tfr_reg(c, pb >> 4);
            uint16_t v2 = read_tfr_reg(c, pb & 0x0F);
            write_tfr_reg(c, pb >> 4, v2);
            write_tfr_reg(c, pb & 0x0F, v1);
            cyc = 8;
            break;
        }
        case 0x1F: { /* TFR */
            uint8_t pb = fetch8(c);
            write_tfr_reg(c, pb & 0x0F, read_tfr_reg(c, pb >> 4));
            cyc = 6;
            break;
        }
        case 0x30: c->x = ea_indexed(c); c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->x == 0 ? CC_Z : 0)); cyc = 4; break; /* LEAX */
        case 0x31: c->y = ea_indexed(c); c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->y == 0 ? CC_Z : 0)); cyc = 4; break; /* LEAY */
        case 0x32: c->s = ea_indexed(c); cyc = 4; break; /* LEAS */
        case 0x33: c->u = ea_indexed(c); cyc = 4; break; /* LEAU */
        case 0x34: { /* PSHS */
            uint8_t m = fetch8(c);
            if (m & 0x80) push_s16(c, c->pc);
            if (m & 0x40) push_s16(c, c->u);
            if (m & 0x20) push_s16(c, c->y);
            if (m & 0x10) push_s16(c, c->x);
            if (m & 0x08) push_s8(c, c->dp);
            if (m & 0x04) push_s8(c, c->b);
            if (m & 0x02) push_s8(c, c->a);
            if (m & 0x01) push_s8(c, c->cc);
            cyc = 5;
            break;
        }
        case 0x35: { /* PULS */
            uint8_t m = fetch8(c);
            if (m & 0x01) c->cc = pull_s8(c);
            if (m & 0x02) c->a  = pull_s8(c);
            if (m & 0x04) c->b  = pull_s8(c);
            if (m & 0x08) c->dp = pull_s8(c);
            if (m & 0x10) c->x  = pull_s16(c);
            if (m & 0x20) c->y  = pull_s16(c);
            if (m & 0x40) c->u  = pull_s16(c);
            if (m & 0x80) c->pc = pull_s16(c);
            cyc = 5;
            break;
        }
        case 0x36: { /* PSHU */
            uint8_t m = fetch8(c);
            if (m & 0x80) push_u16(c, c->pc);
            if (m & 0x40) push_u16(c, c->s);
            if (m & 0x20) push_u16(c, c->y);
            if (m & 0x10) push_u16(c, c->x);
            if (m & 0x08) push_u8(c, c->dp);
            if (m & 0x04) push_u8(c, c->b);
            if (m & 0x02) push_u8(c, c->a);
            if (m & 0x01) push_u8(c, c->cc);
            cyc = 5;
            break;
        }
        case 0x37: { /* PULU */
            uint8_t m = fetch8(c);
            if (m & 0x01) c->cc = pull_u8(c);
            if (m & 0x02) c->a  = pull_u8(c);
            if (m & 0x04) c->b  = pull_u8(c);
            if (m & 0x08) c->dp = pull_u8(c);
            if (m & 0x10) c->x  = pull_u16(c);
            if (m & 0x20) c->y  = pull_u16(c);
            if (m & 0x40) c->s  = pull_u16(c);
            if (m & 0x80) c->pc = pull_u16(c);
            cyc = 5;
            break;
        }
        case 0x39: c->pc = pull_s16(c); cyc = 5; break; /* RTS */
        case 0x3A: c->x = (uint16_t)(c->x + c->b); cyc = 3; break; /* ABX */
        case 0x3B: { /* RTI */
            c->cc = pull_s8(c);
            if (c->cc & CC_E) {
                c->a  = pull_s8(c);
                c->b  = pull_s8(c);
                c->dp = pull_s8(c);
                c->x  = pull_s16(c);
                c->y  = pull_s16(c);
                c->u  = pull_s16(c);
            }
            c->pc = pull_s16(c);
            cyc = (c->cc & CC_E) ? 15 : 6;
            break;
        }
        case 0x3C: c->cc &= fetch8(c); cyc = 20; break; /* CWAI */
        case 0x3D: { /* MUL */
            uint16_t r = (uint16_t)c->a * (uint16_t)c->b;
            dd_cpu_set_d(c, r);
            c->cc &= (uint8_t)~(CC_Z | CC_C);
            if (r == 0) c->cc |= CC_Z;
            if (r & 0x80) c->cc |= CC_C;
            cyc = 11;
            break;
        }
        case 0x3F: enter_interrupt(c, 0xFFFA, true, CC_I | CC_F); cyc = 19; break; /* SWI */
        default:
            c->last_unimpl_op = op;
            c->last_unimpl_pc = start_pc;
            cyc = 2;
            break;
    }

    c->cycles += (uint64_t)cyc;
    return cyc;
}
