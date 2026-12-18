#include "ddragon/machine.h"
#include <string.h>

static uint32_t xbgr444_to_argb(uint8_t lo, uint8_t hi) {
    /* MAME Technos Double Dragon palette (xBGR_444):
     *   palette_ram[i] (0x1000) = GGGG RRRR (hi nibble = G, lo nibble = R)
     *   palette_ext[i] (0x1200) = ---- BBBB (lo nibble = B)
     */
    uint8_t g4 = (uint8_t)((lo >> 4) & 0x0F);
    uint8_t r4 = (uint8_t)(lo & 0x0F);
    uint8_t b4 = (uint8_t)(hi & 0x0F);
    uint8_t r8 = (uint8_t)((r4 << 4) | r4);
    uint8_t g8 = (uint8_t)((g4 << 4) | g4);
    uint8_t b8 = (uint8_t)((b4 << 4) | b4);
    return 0xFF000000u | ((uint32_t)r8 << 16) | ((uint32_t)g8 << 8) | (uint32_t)b8;
}

void dd_video_update_palette(DDMachine *m, int index) {
    if (index < 0 || index >= 512) return;
    m->palette_argb[index] = xbgr444_to_argb(m->palette_ram[index], m->palette_ext[index]);
}

uint8_t dd_machine_read8(void *ctx, uint16_t addr) {
    DDMachine *m = (DDMachine *)ctx;

    if (addr < 0x1000) {
        return m->ram[addr];
    }
    if (addr < 0x1200) {
        return m->palette_ram[addr - 0x1000];
    }
    if (addr < 0x1400) {
        return m->palette_ext[addr - 0x1200];
    }
    if (addr >= 0x1800 && addr < 0x2000) {
        return m->fg_vram[addr - 0x1800];
    }
    if (addr >= 0x2000 && addr < 0x2800) {
        return m->com_ram[(addr - 0x2000) & 0x01FF];
    }
    if (addr >= 0x2800 && addr < 0x3000) {
        return m->sprite_ram[addr - 0x2800];
    }
    if (addr >= 0x3000 && addr < 0x3800) {
        return m->bg_vram[addr - 0x3000];
    }
    if (addr == 0x3800) return m->port_p1;
    if (addr == 0x3801) return m->port_p2;
    if (addr == 0x3802) {
        /* Bit 3 (0x08): VBlank status (1 during VBlank, 0 during active scan)
         * Bit 4 (0x10): /HALT acknowledge from the HD63701 sub-CPU */
        uint8_t v = (uint8_t)(m->port_extra & ~(0x08u | 0x10u));
        if (m->in_vblank) v |= 0x08u;
        if (!m->sub_halted) v |= 0x10u;
        return v;
    }
    if (addr == 0x3803) return m->dsw0;
    if (addr == 0x3804) return m->dsw1;
    if (addr >= 0x380B && addr <= 0x380F) {
        return m->irq_ctrl[addr - 0x380B];
    }
    if (addr >= 0x4000 && addr < 0x8000) {
        if (m->rom.main_banked.size == 0) return 0xFF;
        size_t num_banks = m->rom.main_banked.size / 0x4000;
        if (num_banks == 0) return 0xFF;
        size_t bank = (size_t)(m->rom_bank % num_banks);
        return m->rom.main_banked.data[bank * 0x4000 + (addr - 0x4000)];
    }
    if (addr >= 0x8000) {
        size_t off = (size_t)(addr - 0x8000);
        if (off < m->rom.main_fixed.size) {
            return m->rom.main_fixed.data[off];
        }
        return 0xFF;
    }
    return 0xFF;
}

static uint8_t dd_sub_read8(void *ctx, uint16_t addr) {
    DDMachine *m = (DDMachine *)ctx;
    if (addr < 0x1000) {
        return m->sub_ram[addr];
    }
    if (addr >= 0x8000 && addr < 0x8200) {
        return m->com_ram[addr - 0x8000];
    }
    if (addr >= 0xC000) {
        size_t off = (size_t)(addr - 0xC000);
        if (off < m->rom.sub_cpu.size) {
            return m->rom.sub_cpu.data[off];
        }
    }
    return 0xFF;
}

static void dd_sub_write8(void *ctx, uint16_t addr, uint8_t val) {
    DDMachine *m = (DDMachine *)ctx;
    if (addr < 0x1000) {
        m->sub_ram[addr] = val;
        if (addr == 0x0017) {
            /* Sub-CPU Port 6 bit 0 is active-low /IRQ to Main CPU */
            if (!(val & 0x01u)) {
                dd_cpu_irq(&m->main_cpu);
            }
            m->sub_port6_prev = val;
        }
        return;
    }
    if (addr >= 0x8000 && addr < 0x8200) {
        m->com_ram[addr - 0x8000] = val;
        return;
    }
}

void dd_machine_write8(void *ctx, uint16_t addr, uint8_t val) {
    DDMachine *m = (DDMachine *)ctx;

    if (addr < 0x1000) {
        m->ram[addr] = val;
        return;
    }
    if (addr < 0x1200) {
        int idx = addr - 0x1000;
        m->palette_ram[idx] = val;
        dd_video_update_palette(m, idx);
        return;
    }
    if (addr < 0x1400) {
        int idx = addr - 0x1200;
        m->palette_ext[idx] = val;
        dd_video_update_palette(m, idx);
        return;
    }
    if (addr >= 0x1800 && addr < 0x2000) {
        m->fg_vram[addr - 0x1800] = val;
        return;
    }
    if (addr >= 0x2000 && addr < 0x2800) {
        m->com_ram[(addr - 0x2000) & 0x01FF] = val;
        return;
    }
    if (addr >= 0x2800 && addr < 0x3000) {
        m->sprite_ram[addr - 0x2800] = val;
        return;
    }
    if (addr >= 0x3000 && addr < 0x3800) {
        m->bg_vram[addr - 0x3000] = val;
        return;
    }
    if (addr == 0x3808) {
        /* 76543210:
         *   bit 0: scroll_x bit 8
         *   bit 1: scroll_y bit 8
         *   bit 2: screen flip
         *   bit 3: /sub-CPU reset (0 = reset, 1 = run)
         *   bit 4: sub-CPU halt
         *   bits 5..7: 16 KB ROM bank at 0x4000-0x7FFF
         */
        m->rom_bank = (uint8_t)((val >> 5) & 0x07);
        m->scroll_x = (uint16_t)((m->scroll_x & 0x00FF) | (((uint16_t)(val & 0x01) << 8)));
        m->scroll_y = (uint16_t)((m->scroll_y & 0x00FF) | (((uint16_t)(val & 0x02) << 7)));
        m->sub_halted = (val & 0x10) != 0;
        bool release_reset = (val & 0x08) != 0;
        if (!release_reset) {
            m->sub_cpu.reset_line = true;
        } else if (!m->sub_reset_prev) {
            m->sub_cpu.reset_line = false;
            dd_sub_reset(&m->sub_cpu);
        }
        m->sub_reset_prev = release_reset;
        return;
    }
    if (addr == 0x3809) {
        m->scroll_x = (uint16_t)((m->scroll_x & 0x0100) | val);
        return;
    }
    if (addr == 0x380A) {
        m->scroll_y = (uint16_t)((m->scroll_y & 0x0100) | val);
        return;
    }
    if (addr >= 0x380B && addr <= 0x380F) {
        m->irq_ctrl[addr - 0x380B] = val;
        if (addr == 0x380E) {
            m->sound_latch = val;
            dd_sound_latch_write(&m->sound, val);
        } else if (addr == 0x380F) {
            dd_sub_nmi(&m->sub_cpu);
        }
        return;
    }
}

bool dd_machine_init(DDMachine *m, const char *rom_zip_path, char *err, size_t err_cap) {
    memset(m, 0, sizeof(*m));
    if (!dd_romset_load(&m->rom, rom_zip_path, err, err_cap)) {
        return false;
    }
    if (!dd_gfx_decode(&m->gfx, &m->rom)) {
        dd_romset_free(&m->rom);
        return false;
    }

    /* Active-low inputs idle high */
    m->port_p1 = 0xFF;
    m->port_p2 = 0xFF;
    m->port_extra = 0xFF;
    m->dsw0 = 0xFF;
    m->dsw1 = 0xFF;

    dd_cpu_init(&m->main_cpu, dd_machine_read8, dd_machine_write8, m);
    dd_sub_init(&m->sub_cpu, dd_sub_read8, dd_sub_write8, m);
    dd_sound_init(&m->sound, &m->rom);
    dd_machine_reset(m);
    return true;
}

void dd_machine_free(DDMachine *m) {
    dd_gfx_free(&m->gfx);
    dd_romset_free(&m->rom);
    memset(m, 0, sizeof(*m));
}

void dd_machine_reset(DDMachine *m) {
    memset(m->ram, 0, sizeof(m->ram));
    memset(m->sub_ram, 0, sizeof(m->sub_ram));
    memset(m->fg_vram, 0, sizeof(m->fg_vram));
    memset(m->bg_vram, 0, sizeof(m->bg_vram));
    memset(m->sprite_ram, 0, sizeof(m->sprite_ram));
    memset(m->com_ram, 0, sizeof(m->com_ram));
    m->rom_bank = 0;
    m->scroll_x = 0;
    m->scroll_y = 0;
    m->frame_count = 0;
    m->sub_port6_prev = 0xFF;
    m->sub_reset_prev = false;
    m->sub_halted = false;
#ifdef DDRAGON_HAS_RECOMP
    m->use_recomp = true;
#else
    m->use_recomp = false;
#endif
    for (int i = 0; i < 512; i++) {
        m->palette_argb[i] = 0xFF000000u;
    }
    dd_cpu_reset(&m->main_cpu);
    dd_sub_reset(&m->sub_cpu);
    dd_sound_reset(&m->sound);
    m->sub_cpu.reset_line = true;
}

void dd_machine_run_frame(DDMachine *m) {
    /* Interleave 3 MHz HD6309 main CPU and 2 MHz HD63701 sub-CPU across 262 scanlines */
    const int scanlines = 262;
    const int main_per_line = 200;
    const int sub_per_line  = 133;

    for (int line = 0; line < scanlines; line++) {
        m->in_vblank = (line >= 240);
        if (line == 128) {
            /* Mid-frame FIRQ (0x80A4 -> JSR $898E) polls coins & service */
            dd_cpu_firq(&m->main_cpu);
        }
        if (line == 240) {
            /* VBlank triggers NMI (0x8068) on Double Dragon main CPU */
            dd_cpu_nmi(&m->main_cpu);
        }
        int mc = 0;
        while (mc < main_per_line && !m->main_cpu.halted) {
#ifdef DDRAGON_HAS_RECOMP
            mc += m->use_recomp ? dd_recomp_step(m) : dd_cpu_step(&m->main_cpu);
#else
            mc += dd_cpu_step(&m->main_cpu);
#endif
        }
        int sc = 0;
        while (sc < sub_per_line && !m->sub_halted) {
            sc += dd_sub_step(&m->sub_cpu);
        }
    }
    m->in_vblank = false;
    dd_sound_run_frame(&m->sound);

    m->frame_count++;
    dd_video_render_frame(m);
}
