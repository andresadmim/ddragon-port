#ifndef DDRAGON_MACHINE_H
#define DDRAGON_MACHINE_H

#include <stdbool.h>
#include <stdint.h>
#include "ddragon/rom_set.h"
#include "ddragon/gfx.h"
#include "ddragon/cpu6309.h"
#include "ddragon/cpu63701.h"
#include "ddragon/sound.h"

#define DD_SCREEN_W 256
#define DD_SCREEN_H 240

typedef struct {
    DDRomSet  rom;
    DDGfxBank gfx;
    DD6309       main_cpu;
    DD63701      sub_cpu;
    DDSoundBoard sound;

    /* Main CPU RAM & Video RAM (ddragon_main_map) */
    uint8_t ram[0x1000];         /* 0x0000 - 0x0FFF */
    uint8_t sub_ram[0x1000];     /* Sub-CPU 0x0000 - 0x0FFF */
    uint8_t palette_ram[0x0200]; /* 0x1000 - 0x11FF */
    uint8_t palette_ext[0x0200]; /* 0x1200 - 0x13FF */
    uint8_t fg_vram[0x0800];     /* 0x1800 - 0x1FFF */
    uint8_t com_ram[0x0200];     /* 0x2000 - 0x21FF (shared with HD63701) */
    uint8_t sprite_ram[0x0800];  /* 0x2800 - 0x2FFF */
    uint8_t bg_vram[0x0800];     /* 0x3000 - 0x37FF */

    /* Decoded 512-entry ARGB8888 palette (xBGR444 -> 0xFFRRGGBB) */
    uint32_t palette_argb[512];

    /* Hardware registers */
    uint8_t  rom_bank;           /* 0x3808 write */
    uint16_t scroll_x;           /* 0x3809 low + high bits */
    uint16_t scroll_y;           /* 0x380A low + high bits */
    uint8_t  sound_latch;
    uint8_t  irq_ctrl[5];        /* 0x380B - 0x380F */
    uint8_t  sub_port6_prev;     /* Sub-CPU Port 6 edge detector -> main IRQ */
    bool     sub_reset_prev;
    bool     sub_halted;         /* 0x3808 bit 4 -> reflected inverted in 0x3802 bit 4 */
    bool     in_vblank;          /* reflected in 0x3802 bit 3 (0x08) */

    /* Active-low arcade input ports */
    uint8_t  port_p1;            /* 0x3800 */
    uint8_t  port_p2;            /* 0x3801 */
    uint8_t  port_extra;         /* 0x3802 (coins, start, etc.) */
    uint8_t  dsw0;               /* 0x3803 */
    uint8_t  dsw1;               /* 0x3804 */

    /* Framebuffer (256x240 ARGB8888) */
    uint32_t framebuffer[DD_SCREEN_W * DD_SCREEN_H];
    uint64_t frame_count;
    bool     use_recomp;         /* Use static-recompiled C blocks (generated_main.c) */
} DDMachine;

#ifdef DDRAGON_HAS_RECOMP
int dd_recomp_step(DDMachine *m);
#endif

bool dd_machine_init(DDMachine *m, const char *rom_zip_path, char *err, size_t err_cap);
void dd_machine_free(DDMachine *m);
void dd_machine_reset(DDMachine *m);

/* Execute one video frame (~57.44 Hz, ~52,000 cycles at 3 MHz) and render framebuffer */
void dd_machine_run_frame(DDMachine *m);

/* Bus accessors */
uint8_t dd_machine_read8(void *ctx, uint16_t addr);
void    dd_machine_write8(void *ctx, uint16_t addr, uint8_t val);

/* Video renderer */
void dd_video_update_palette(DDMachine *m, int index);
void dd_video_render_frame(DDMachine *m);

#endif /* DDRAGON_MACHINE_H */
