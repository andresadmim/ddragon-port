#include "ddragon/machine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t read_vec(const DDMachine *m, uint16_t addr) {
    uint16_t hi = dd_machine_read8((void *)m, addr);
    uint16_t lo = dd_machine_read8((void *)m, (uint16_t)(addr + 1));
    return (uint16_t)((hi << 8) | lo);
}

static void make_preview_palette(uint32_t pal[16]) {
    static const uint32_t base[16] = {
        0xFF101018, 0xFF282838, 0xFF405070, 0xFF6080B0,
        0xFF90B8E8, 0xFFD8ECFF, 0xFF482818, 0xFF884828,
        0xFFD08040, 0xFFF8C078, 0xFF286028, 0xFF58A848,
        0xFFA02020, 0xFFE84838, 0xFFE8C828, 0xFFFFFFFF
    };
    memcpy(pal, base, sizeof(base));
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Uso: %s <ddragon.zip> [--dump-bmp <carpeta>] [--boot-test <pasos>]\n", argv[0]);
        return 1;
    }

    const char *zip_path = argv[1];
    const char *dump_dir = NULL;
    const char *save_frame = NULL;
    int boot_steps = 0;
    int run_frames = 0;

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--dump-bmp") == 0 && i + 1 < argc) {
            dump_dir = argv[++i];
        } else if (strcmp(argv[i], "--boot-test") == 0 && i + 1 < argc) {
            boot_steps = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            run_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--save-frame") == 0 && i + 1 < argc) {
            save_frame = argv[++i];
        }
    }

    DDMachine *m = (DDMachine *)calloc(1, sizeof(DDMachine));
    if (!m) return 1;

    char err[256] = {0};
    if (!dd_machine_init(m, zip_path, err, sizeof(err))) {
        fprintf(stderr, "Error: %s\n", err);
        free(m);
        return 1;
    }

    printf("=== Double Dragon ROM Inspector ===\n");
    printf("Archivo: %s\n", zip_path);
    printf("  main_fixed  (0x8000-0xFFFF): %6zu bytes (%d archivo/s)\n", m->rom.main_fixed.size, m->rom.main_fixed.file_count);
    printf("  main_banked (0x4000-0x7FFF): %6zu bytes (%d archivo/s, %zu bancos de 16KB)\n",
           m->rom.main_banked.size, m->rom.main_banked.file_count, m->rom.main_banked.size / 0x4000);
    printf("  sub_cpu     (HD63701)      : %6zu bytes (%d archivo/s)\n", m->rom.sub_cpu.size, m->rom.sub_cpu.file_count);
    printf("  sound_cpu   (MC6809)       : %6zu bytes (%d archivo/s)\n", m->rom.sound_cpu.size, m->rom.sound_cpu.file_count);
    printf("  chars       (8x8 4bpp)     : %6zu bytes -> %d chars\n", m->rom.chars.size, m->gfx.chars.count);
    printf("  tiles       (16x16 4bpp)   : %6zu bytes -> %d tiles\n", m->rom.tiles.size, m->gfx.tiles.count);
    printf("  sprites     (16x16 4bpp)   : %6zu bytes -> %d sprites\n", m->rom.sprites.size, m->gfx.sprites.count);
    printf("  adpcm1 / 2                 : %6zu / %zu bytes\n", m->rom.adpcm1.size, m->rom.adpcm2.size);
    printf("  proms                      : %6zu bytes\n", m->rom.proms.size);

    if (m->rom.main_fixed.size >= 0x8000) {
        printf("\n=== Vectores HD6309 / MC6809 ===\n");
        printf("  RESET (0xFFFE): 0x%04X\n", read_vec(m, 0xFFFE));
        printf("  NMI   (0xFFFC): 0x%04X\n", read_vec(m, 0xFFFC));
        printf("  SWI   (0xFFFA): 0x%04X\n", read_vec(m, 0xFFFA));
        printf("  IRQ   (0xFFF8): 0x%04X\n", read_vec(m, 0xFFF8));
        printf("  FIRQ  (0xFFF6): 0x%04X\n", read_vec(m, 0xFFF6));
        printf("  SWI2  (0xFFF4): 0x%04X\n", read_vec(m, 0xFFF4));
        printf("  SWI3  (0xFFF2): 0x%04X\n", read_vec(m, 0xFFF2));
    }

    if (boot_steps > 0) {
        printf("\n=== Boot test (%d instrucciones) ===\n", boot_steps);
        for (int i = 0; i < boot_steps; i++) {
            dd_cpu_step(&m->main_cpu);
        }
        printf("  PC=0x%04X A=%02X B=%02X X=%04X Y=%04X U=%04X S=%04X DP=%02X CC=%02X bank=%u\n",
               m->main_cpu.pc, m->main_cpu.a, m->main_cpu.b,
               m->main_cpu.x, m->main_cpu.y, m->main_cpu.u, m->main_cpu.s,
               m->main_cpu.dp, m->main_cpu.cc, m->rom_bank);
        if (m->main_cpu.last_unimpl_op) {
            printf("  Ultimo opcode sin implementar: 0x%04X en PC=0x%04X\n",
                   m->main_cpu.last_unimpl_op, m->main_cpu.last_unimpl_pc);
        }
    }

    if (run_frames > 0) {
        printf("\n=== Simulando %d frames (Main 6309 + Sub 63701) ===\n", run_frames);
        for (int f = 0; f < run_frames; f++) {
            dd_machine_run_frame(m);
        }
        int non_black = 0;
        for (int i = 0; i < DD_SCREEN_W * DD_SCREEN_H; i++) {
            if ((m->framebuffer[i] & 0x00FFFFFFu) != 0) non_black++;
        }
        int pal_nonzero = 0;
        for (int i = 0; i < 512; i++) {
            if ((m->palette_argb[i] & 0x00FFFFFFu) != 0) pal_nonzero++;
        }
        int fg_nonzero = 0, bg_nonzero = 0, spr_nonzero = 0;
        for (int i = 0; i < 0x800; i++) {
            if (m->fg_vram[i]) fg_nonzero++;
            if (m->bg_vram[i]) bg_nonzero++;
            if (m->sprite_ram[i]) spr_nonzero++;
        }
        printf("  MAIN: PC=0x%04X A=%02X B=%02X X=%04X Y=%04X S=%04X CC=%02X bank=%u insns=%llu\n",
               m->main_cpu.pc, m->main_cpu.a, m->main_cpu.b,
               m->main_cpu.x, m->main_cpu.y, m->main_cpu.s, m->main_cpu.cc,
               m->rom_bank, (unsigned long long)m->main_cpu.insn_count);
        printf("  SUB : PC=0x%04X A=%02X B=%02X X=%04X SP=%04X CC=%02X rst=%d insns=%llu\n",
               m->sub_cpu.pc, m->sub_cpu.a, m->sub_cpu.b,
               m->sub_cpu.x, m->sub_cpu.sp, m->sub_cpu.cc,
               m->sub_cpu.reset_line ? 1 : 0, (unsigned long long)m->sub_cpu.insn_count);
        int aud_nonzero = 0;
        for (int i = 0; i < m->sound.audio_samples * 2; i++) {
            if (m->sound.audio_buf[i] != 0) aud_nonzero++;
        }
        printf("  SND : PC=0x%04X insns=%llu latch=0x%02X ym2151_active=0x%02X aud_nz=%d/%d\n",
               m->sound.cpu.pc, (unsigned long long)m->sound.cpu.insn_count,
               m->sound.latch, m->sound.opm.active_channels,
               aud_nonzero, m->sound.audio_samples * 2);
        printf("  VRAM: pal=%d/512 fg=%d bg=%d spr=%d non_black_px=%d/%d\n",
               pal_nonzero, fg_nonzero, bg_nonzero, spr_nonzero, non_black, DD_SCREEN_W * DD_SCREEN_H);
        printf("  SPRITES (all active 5-byte entries):\n");
        int shown = 0;
        for (int off = 0; off + 4 < 0x800 && shown < 64; off += 5) {
            if (m->sprite_ram[off + 1] & 0x80) {
                printf("    @%03X: %02X %02X %02X %02X %02X\n", off,
                       m->sprite_ram[off], m->sprite_ram[off+1], m->sprite_ram[off+2],
                       m->sprite_ram[off+3], m->sprite_ram[off+4]);
                shown++;
            }
        }
        printf("  FG_VRAM (first 12 non-zero 2-byte entries):\n");
        int fgs = 0;
        for (int off = 0; off + 1 < 0x800 && fgs < 12; off += 2) {
            if (m->fg_vram[off] || m->fg_vram[off+1]) {
                printf("    @%03X: attr=%02X lo=%02X\n", off, m->fg_vram[off], m->fg_vram[off+1]);
                fgs++;
            }
        }
        if (m->main_cpu.last_unimpl_op) {
            printf("  MAIN unimpl: 0x%04X @ 0x%04X\n", m->main_cpu.last_unimpl_op, m->main_cpu.last_unimpl_pc);
        }
        if (m->sub_cpu.last_unimpl_op) {
            printf("  SUB  unimpl: 0x%02X @ 0x%04X\n", m->sub_cpu.last_unimpl_op, m->sub_cpu.last_unimpl_pc);
        }
        if (save_frame) {
            FILE *fp = fopen(save_frame, "wb");
            if (fp) {
                int w = DD_SCREEN_W, h = DD_SCREEN_H, stride = w * 3;
                uint32_t pxb = (uint32_t)(stride * h), fs = 54 + pxb;
                uint8_t hdr[54] = {0};
                hdr[0]='B'; hdr[1]='M';
                hdr[2]=(uint8_t)fs; hdr[3]=(uint8_t)(fs>>8); hdr[4]=(uint8_t)(fs>>16); hdr[5]=(uint8_t)(fs>>24);
                hdr[10]=54; hdr[14]=40;
                hdr[18]=(uint8_t)w; hdr[19]=(uint8_t)(w>>8);
                hdr[22]=(uint8_t)h; hdr[23]=(uint8_t)(h>>8);
                hdr[26]=1; hdr[28]=24;
                hdr[34]=(uint8_t)pxb; hdr[35]=(uint8_t)(pxb>>8); hdr[36]=(uint8_t)(pxb>>16); hdr[37]=(uint8_t)(pxb>>24);
                fwrite(hdr, 1, 54, fp);
                for (int y = h - 1; y >= 0; y--) {
                    for (int x = 0; x < w; x++) {
                        uint32_t c = m->framebuffer[y * w + x];
                        uint8_t bgr[3] = { (uint8_t)c, (uint8_t)(c >> 8), (uint8_t)(c >> 16) };
                        fwrite(bgr, 1, 3, fp);
                    }
                }
                fclose(fp);
                printf("  Frame guardado en: %s\n", save_frame);
            }
        }
    }

    if (dump_dir) {
        uint32_t pal[16];
        make_preview_palette(pal);
        char out[512];
        if (m->gfx.chars.count > 0) {
            snprintf(out, sizeof(out), "%s/chars.bmp", dump_dir);
            if (dd_gfx_save_sheet_bmp(&m->gfx.chars, pal, 32, out))
                printf("Exportado: %s\n", out);
        }
        if (m->gfx.tiles.count > 0) {
            snprintf(out, sizeof(out), "%s/tiles.bmp", dump_dir);
            if (dd_gfx_save_sheet_bmp(&m->gfx.tiles, pal, 32, out))
                printf("Exportado: %s\n", out);
        }
        if (m->gfx.sprites.count > 0) {
            snprintf(out, sizeof(out), "%s/sprites.bmp", dump_dir);
            if (dd_gfx_save_sheet_bmp(&m->gfx.sprites, pal, 32, out))
                printf("Exportado: %s\n", out);
        }
    }

    dd_machine_free(m);
    free(m);
    return 0;
}
