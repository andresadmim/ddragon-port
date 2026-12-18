#!/usr/bin/env python3
"""
recomp6309.py — MC6809 / HD6309 Static Disassembler & C Recompiler
for Double Dragon (1987 Arcade, ddragon.zip).

Reads the fixed maincpu ROM (21j-1*, mapped at 0x8000-0xFFFF) from ddragon.zip,
discovers reachable code starting from the hardware interrupt/reset vectors via
recursive descent, and lifts instructions into native C basic blocks in
build/generated/generated_main.c (with exact fallback to dd_cpu_step for
unlifted opcodes).
"""

import argparse
import os
import struct
import zipfile
from collections import deque

SHORT_BRANCHES = {
    0x20: "BRA", 0x21: "BRN", 0x22: "BHI", 0x23: "BLS",
    0x24: "BCC", 0x25: "BCS", 0x26: "BNE", 0x27: "BEQ",
    0x28: "BVC", 0x29: "BVS", 0x2A: "BPL", 0x2B: "BMI",
    0x2C: "BGE", 0x2D: "BLT", 0x2E: "BGT", 0x2F: "BLE",
}

COND_C = {
    "BRA": "1",
    "BRN": "0",
    "BHI": "!(c->cc & (CC_C | CC_Z))",
    "BLS": "(c->cc & (CC_C | CC_Z))",
    "BCC": "!(c->cc & CC_C)",
    "BCS": "(c->cc & CC_C)",
    "BNE": "!(c->cc & CC_Z)",
    "BEQ": "(c->cc & CC_Z)",
    "BVC": "!(c->cc & CC_V)",
    "BVS": "(c->cc & CC_V)",
    "BPL": "!(c->cc & CC_N)",
    "BMI": "(c->cc & CC_N)",
    "BGE": "(((c->cc & CC_N) != 0) == ((c->cc & CC_V) != 0))",
    "BLT": "(((c->cc & CC_N) != 0) != ((c->cc & CC_V) != 0))",
    "BGT": "(!(c->cc & CC_Z) && (((c->cc & CC_N) != 0) == ((c->cc & CC_V) != 0)))",
    "BLE": "((c->cc & CC_Z) || (((c->cc & CC_N) != 0) != ((c->cc & CC_V) != 0)))",
}

def s8(b: int) -> int:
    return b - 256 if b >= 128 else b

def s16(w: int) -> int:
    return w - 65536 if w >= 32768 else w

def indexed_extra_bytes(pb: int) -> int:
    if (pb & 0x80) == 0:
        return 0
    low = pb & 0x0F
    if low in (0x8, 0xC):
        return 1
    if low in (0x9, 0xD, 0xF):
        return 2
    return 0

def decode_insn(rom: bytes, pc: int):
    """Return (length, mnemonic, branch_target_or_None, is_call, terminates_block, lifted_c)."""
    def u8(a):
        off = a - 0x8000
        return rom[off] if 0 <= off < len(rom) else 0xFF
    def u16(a):
        return (u8(a) << 8) | u8(a + 1)

    op = u8(pc)

    # Page 0x10
    if op == 0x10:
        op2 = u8(pc + 1)
        if 0x21 <= op2 <= 0x2F:
            bname = SHORT_BRANCHES[op2]
            tgt = (pc + 4 + s16(u16(pc + 2))) & 0xFFFF
            c_stmt = f"if ({COND_C[bname]}) {{ c->pc = 0x{tgt:04X}u; return; }}"
            return 4, f"L{bname} ${tgt:04X}", tgt, False, False, c_stmt
        if op2 == 0x8E:
            imm = u16(pc + 2)
            return 4, f"LDY #${imm:04X}", None, False, False, f"c->y = 0x{imm:04X}u; SET_NZ16(c, c->y);"
        if op2 == 0xCE:
            imm = u16(pc + 2)
            return 4, f"LDS #${imm:04X}", None, False, False, f"c->s = 0x{imm:04X}u; SET_NZ16(c, c->s);"
        if op2 in (0x83, 0x8C):
            return 4, f"P10_{op2:02X} #${u16(pc+2):04X}", None, False, False, None
        if op2 in (0x93, 0x9C, 0x9E, 0x9F, 0xDE, 0xDF):
            return 3, f"P10_{op2:02X} <${u8(pc+2):02X}", None, False, False, None
        if op2 in (0xA3, 0xAC, 0xAE, 0xAF, 0xEE, 0xEF):
            pb = u8(pc + 2)
            return 3 + indexed_extra_bytes(pb), f"P10_{op2:02X} [idx:{pb:02X}]", None, False, False, None
        if op2 in (0xB3, 0xBC, 0xBE, 0xBF, 0xFE, 0xFF):
            return 4, f"P10_{op2:02X} ${u16(pc+2):04X}", None, False, False, None
        return 2, f"P10_{op2:02X}", None, False, False, None

    # Page 0x11
    if op == 0x11:
        op2 = u8(pc + 1)
        if op2 == 0x3D:
            imm = u8(pc + 2)
            return 3, f"LDMD #${imm:02X}", None, False, False, f"c->md = 0x{imm:02X}u;"
        if op2 in (0x83, 0x8C):
            return 4, f"P11_{op2:02X} #${u16(pc+2):04X}", None, False, False, None
        if op2 in (0x93, 0x9C):
            return 3, f"P11_{op2:02X} <${u8(pc+2):02X}", None, False, False, None
        if op2 in (0xA3, 0xAC):
            pb = u8(pc + 2)
            return 3 + indexed_extra_bytes(pb), f"P11_{op2:02X} [idx:{pb:02X}]", None, False, False, None
        if op2 in (0xB3, 0xBC):
            return 4, f"P11_{op2:02X} ${u16(pc+2):04X}", None, False, False, None
        return 2, f"P11_{op2:02X}", None, False, False, None

    # Short branches
    if op in SHORT_BRANCHES:
        bname = SHORT_BRANCHES[op]
        tgt = (pc + 2 + s8(u8(pc + 1))) & 0xFFFF
        c_stmt = f"if ({COND_C[bname]}) {{ c->pc = 0x{tgt:04X}u; return; }}"
        return 2, f"{bname} ${tgt:04X}", tgt, False, (op == 0x20), c_stmt

    # Direct lifted inherent / imm / ext opcodes
    if op == 0x12:
        return 1, "NOP", None, False, False, "/* NOP */"
    if op == 0x4F:
        return 1, "CLRA", None, False, False, "c->a = 0; c->cc = (uint8_t)((c->cc & ~(CC_N|CC_V|CC_C)) | CC_Z);"
    if op == 0x5F:
        return 1, "CLRB", None, False, False, "c->b = 0; c->cc = (uint8_t)((c->cc & ~(CC_N|CC_V|CC_C)) | CC_Z);"
    if op == 0x4C:
        return 1, "INCA", None, False, False, "c->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if (c->a == 0x7Fu) c->cc |= CC_V; c->a++; if (!c->a) c->cc |= CC_Z; if (c->a & 0x80u) c->cc |= CC_N;"
    if op == 0x5C:
        return 1, "INCB", None, False, False, "c->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if (c->b == 0x7Fu) c->cc |= CC_V; c->b++; if (!c->b) c->cc |= CC_Z; if (c->b & 0x80u) c->cc |= CC_N;"
    if op == 0x4A:
        return 1, "DECA", None, False, False, "c->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if (c->a == 0x80u) c->cc |= CC_V; c->a--; if (!c->a) c->cc |= CC_Z; if (c->a & 0x80u) c->cc |= CC_N;"
    if op == 0x5A:
        return 1, "DECB", None, False, False, "c->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if (c->b == 0x80u) c->cc |= CC_V; c->b--; if (!c->b) c->cc |= CC_Z; if (c->b & 0x80u) c->cc |= CC_N;"
    if op == 0x1A:
        imm = u8(pc + 1)
        return 2, f"ORCC #${imm:02X}", (pc + 2) & 0xFFFF, False, True, f"c->cc |= 0x{imm:02X}u; c->pc = 0x{(pc+2)&0xFFFF:04X}u; return;"
    if op == 0x1C:
        imm = u8(pc + 1)
        return 2, f"ANDCC #${imm:02X}", (pc + 2) & 0xFFFF, False, True, f"c->cc &= 0x{imm:02X}u; c->pc = 0x{(pc+2)&0xFFFF:04X}u; return;"
    if op == 0x86:
        imm = u8(pc + 1)
        return 2, f"LDA #${imm:02X}", None, False, False, f"c->a = 0x{imm:02X}u; SET_NZ8(c, c->a);"
    if op == 0xC6:
        imm = u8(pc + 1)
        return 2, f"LDB #${imm:02X}", None, False, False, f"c->b = 0x{imm:02X}u; SET_NZ8(c, c->b);"
    if op == 0xCC:
        imm = u16(pc + 1)
        return 3, f"LDD #${imm:04X}", None, False, False, f"dd_cpu_set_d(c, 0x{imm:04X}u); SET_NZ16(c, 0x{imm:04X}u);"
    if op == 0x8E:
        imm = u16(pc + 1)
        return 3, f"LDX #${imm:04X}", None, False, False, f"c->x = 0x{imm:04X}u; SET_NZ16(c, c->x);"
    if op == 0xCE:
        imm = u16(pc + 1)
        return 3, f"LDU #${imm:04X}", None, False, False, f"c->u = 0x{imm:04X}u; SET_NZ16(c, c->u);"
    if op == 0xB6:
        ea = u16(pc + 1)
        return 3, f"LDA ${ea:04X}", None, False, False, f"c->a = dd_machine_read8(m, 0x{ea:04X}u); SET_NZ8(c, c->a);"
    if op == 0xB7:
        ea = u16(pc + 1)
        return 3, f"STA ${ea:04X}", None, False, False, f"dd_machine_write8(m, 0x{ea:04X}u, c->a); SET_NZ8(c, c->a);"
    if op == 0xF6:
        ea = u16(pc + 1)
        return 3, f"LDB ${ea:04X}", None, False, False, f"c->b = dd_machine_read8(m, 0x{ea:04X}u); SET_NZ8(c, c->b);"
    if op == 0xF7:
        ea = u16(pc + 1)
        return 3, f"STB ${ea:04X}", None, False, False, f"dd_machine_write8(m, 0x{ea:04X}u, c->b); SET_NZ8(c, c->b);"
    if op == 0x96:
        dp = u8(pc + 1)
        return 2, f"LDA <${dp:02X}", None, False, False, f"c->a = dd_machine_read8(m, (uint16_t)(((uint16_t)c->dp << 8) | 0x{dp:02X}u)); SET_NZ8(c, c->a);"
    if op == 0x97:
        dp = u8(pc + 1)
        return 2, f"STA <${dp:02X}", None, False, False, f"dd_machine_write8(m, (uint16_t)(((uint16_t)c->dp << 8) | 0x{dp:02X}u), c->a); SET_NZ8(c, c->a);"
    if op == 0x16:
        tgt = (pc + 3 + s16(u16(pc + 1))) & 0xFFFF
        return 3, f"LBRA ${tgt:04X}", tgt, False, True, f"c->pc = 0x{tgt:04X}u; return;"
    if op == 0x17:
        tgt = (pc + 3 + s16(u16(pc + 1))) & 0xFFFF
        return 3, f"LBSR ${tgt:04X}", tgt, True, False, None
    if op == 0x8D:
        tgt = (pc + 2 + s8(u8(pc + 1))) & 0xFFFF
        return 2, f"BSR ${tgt:04X}", tgt, True, False, None
    if op == 0xBD:
        tgt = u16(pc + 1)
        return 3, f"JSR ${tgt:04X}", tgt, True, False, None
    if op == 0x7E:
        tgt = u16(pc + 1)
        return 3, f"JMP ${tgt:04X}", tgt, False, True, f"c->pc = 0x{tgt:04X}u; return;"
    if op == 0x6E:
        pb = u8(pc + 1)
        return 2 + indexed_extra_bytes(pb), f"JMP [idx:{pb:02X}]", None, False, True, None
    if op == 0x0E:
        return 2, f"JMP <${u8(pc+1):02X}", None, False, True, None
    if op == 0x39:
        return 1, "RTS", None, False, True, None
    if op == 0x3B:
        return 1, "RTI", None, False, True, None
    if op in (0x13, 0x19, 0x1D, 0x3A, 0x3D, 0x3F) or (0x40 <= op <= 0x5F):
        return 1, f"OP_{op:02X}", None, False, False, None
    if op in (0x1E, 0x1F, 0x34, 0x35, 0x36, 0x37, 0x3C):
        if op in (0x1E, 0x1F):
            return 2, f"OP_{op:02X} #${u8(pc+1):02X}", (pc + 2) & 0xFFFF, False, True, None
        term = (op == 0x3C) or (op in (0x35, 0x37) and (u8(pc + 1) & 0x80) != 0)
        return 2, f"OP_{op:02X} #${u8(pc+1):02X}", None, False, term, None
    if op < 0x10:
        return 2, f"DIR_{op:02X} <${u8(pc+1):02X}", None, False, False, None
    if 0x30 <= op <= 0x33 or 0x60 <= op <= 0x6F:
        pb = u8(pc + 1)
        return 2 + indexed_extra_bytes(pb), f"IDX_{op:02X} [idx:{pb:02X}]", None, False, False, None
    if 0x70 <= op <= 0x7F:
        return 3, f"EXT_{op:02X} ${u16(pc+1):04X}", None, False, False, None
    if op >= 0x80:
        mode = (op >> 4) & 3
        lo = op & 0x0F
        if mode == 0:
            is16 = lo in (0x3, 0xC, 0xE)
            if is16:
                return 3, f"IMM16_{op:02X} #${u16(pc+1):04X}", None, False, False, None
            return 2, f"IMM8_{op:02X} #${u8(pc+1):02X}", None, False, False, None
        if mode == 1:
            return 2, f"DIR_{op:02X} <${u8(pc+1):02X}", None, False, False, None
        if mode == 2:
            pb = u8(pc + 1)
            return 2 + indexed_extra_bytes(pb), f"IDX_{op:02X} [idx:{pb:02X}]", None, False, False, None
        return 3, f"EXT_{op:02X} ${u16(pc+1):04X}", None, False, False, None
    return 1, f"DB ${op:02X}", None, False, False, None

def load_fixed_rom(zip_path: str) -> bytes:
    with zipfile.ZipFile(zip_path, "r") as zf:
        for info in sorted(zf.infolist(), key=lambda i: i.filename.lower()):
            base = os.path.basename(info.filename).lower()
            if len(base) >= 5 and base.startswith(("21j-1", "21a-1", "21b-1")):
                return zf.read(info)
    raise RuntimeError("No se encontro la ROM fija 21j-1* dentro del ZIP")

def discover_and_emit(rom: bytes, out_dir: str):
    os.makedirs(out_dir, exist_ok=True)
    vec_addrs = {
        "SWI3":  0xFFF2, "SWI2": 0xFFF4, "FIRQ": 0xFFF6,
        "IRQ":   0xFFF8, "SWI":  0xFFFA, "NMI":  0xFFFC, "RESET": 0xFFFE,
    }
    entries = {}
    for name, va in vec_addrs.items():
        off = va - 0x8000
        if 0 <= off + 1 < len(rom):
            entries[name] = struct.unpack(">H", rom[off:off + 2])[0]

    queue = deque()
    blocks = set()
    functions = set()
    for name, addr in entries.items():
        if 0x8000 <= addr < 0xFFF0:
            queue.append(addr)
            blocks.add(addr)
            functions.add(addr)

    visited = {}
    lifted_count = 0
    while queue:
        pc = queue.popleft()
        while 0x8000 <= pc < 0xFFF0 and pc not in visited:
            length, mnem, target, is_call, terminates, lifted_c = decode_insn(rom, pc)
            visited[pc] = (length, mnem, target, is_call, terminates, lifted_c)
            if lifted_c is not None:
                lifted_count += 1
            if target is not None and 0x8000 <= target < 0xFFF0:
                blocks.add(target)
                if is_call:
                    functions.add(target)
                if target not in visited:
                    queue.append(target)
            if terminates:
                break
            pc = (pc + length) & 0xFFFF

    c_path = os.path.join(out_dir, "generated_main.c")
    with open(c_path, "w", encoding="utf-8") as f:
        f.write("/* Auto-generated by tools/recomp6309.py — Double Dragon 6309 static recompiler */\n")
        f.write('#include "ddragon/machine.h"\n\n')
        f.write("#define SET_NZ8(c, v)  do { uint8_t _v=(v); (c)->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if(!_v) (c)->cc|=CC_Z; if(_v&0x80) (c)->cc|=CC_N; } while(0)\n")
        f.write("#define SET_NZ16(c, v) do { uint16_t _v=(v); (c)->cc &= (uint8_t)~(CC_N|CC_Z|CC_V); if(!_v) (c)->cc|=CC_Z; if(_v&0x8000) (c)->cc|=CC_N; } while(0)\n\n")

        for baddr in sorted(blocks):
            f.write(f"static int dd_blk_{baddr:04X}(DDMachine *m) {{\n")
            f.write("    DD6309 *c = &m->main_cpu;\n")
            f.write("    int cyc = 0;\n")
            pc = baddr
            while pc in visited:
                if pc != baddr and pc in blocks:
                    f.write(f"    c->pc = 0x{pc:04X}u; return cyc;\n")
                    break
                length, mnem, _, is_call, terminates, lifted_c = visited[pc]
                next_pc = (pc + length) & 0xFFFF
                if lifted_c is not None:
                    lifted_adj = lifted_c.replace("return;", "return cyc;")
                    f.write(f"    /* {pc:04X}: {mnem} */ c->pc = 0x{next_pc:04X}u; c->insn_count++; cyc += 3; c->cycles += 3; {lifted_adj}\n")
                else:
                    f.write(f"    /* {pc:04X}: {mnem} */ c->pc = 0x{pc:04X}u; cyc += dd_cpu_step(c); if (c->pc != 0x{next_pc:04X}u) return cyc;\n")
                    if terminates or is_call:
                        f.write("    return cyc;\n")
                        break
                if terminates or is_call:
                    break
                pc = next_pc
            f.write(f"    c->pc = 0x{pc:04X}u; return cyc;\n}}\n\n")

        f.write("int dd_recomp_step(DDMachine *m) {\n")
        f.write("    DD6309 *c = &m->main_cpu;\n")
        f.write("    if (c->nmi_pending || (c->firq_pending && !(c->cc & CC_F)) || (c->irq_pending && !(c->cc & CC_I))) {\n")
        f.write("        return dd_cpu_step(c);\n")
        f.write("    }\n")
        f.write("    switch (c->pc) {\n")
        for baddr in sorted(blocks):
            f.write(f"        case 0x{baddr:04X}u: return dd_blk_{baddr:04X}(m);\n")
        f.write("        default: return dd_cpu_step(c);\n")
        f.write("    }\n")
        f.write("}\n")

    asm_path = os.path.join(out_dir, "disasm_main.txt")
    with open(asm_path, "w", encoding="utf-8") as f:
        for pc in sorted(visited):
            length, mnem, _, _, _, lifted_c = visited[pc]
            raw = " ".join(f"{rom[pc - 0x8000 + i]:02X}" for i in range(length))
            tag = " ; [LIFTED]" if lifted_c is not None else ""
            if pc in functions:
                tag += " [FUNC]"
            f.write(f"{pc:04X}: {raw:<12s} {mnem}{tag}\n")

    print(f"Vectores: { {k: f'0x{v:04X}' for k, v in entries.items()} }")
    print(f"Instrucciones: {len(visited)} | Lifted a C nativo: {lifted_count} ({lifted_count*100//max(len(visited),1)}%) | Bloques: {len(blocks)} | Funciones: {len(functions)}")
    print(f"Generados:\n  {c_path}\n  {asm_path}")

def main():
    ap = argparse.ArgumentParser(description="Double Dragon 6309 static recompiler")
    ap.add_argument("rom_zip", help="Ruta a ddragon.zip")
    ap.add_argument("-o", "--out", default="build/generated", help="Carpeta de salida")
    args = ap.parse_args()
    rom = load_fixed_rom(args.rom_zip)
    discover_and_emit(rom, args.out)

if __name__ == "__main__":
    main()
