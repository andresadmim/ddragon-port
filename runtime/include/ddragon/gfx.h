#ifndef DDRAGON_GFX_H
#define DDRAGON_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ddragon/rom_set.h"

typedef struct {
    uint8_t *pixels;  /* count * width * height, values 0..15 (4bpp palette index) */
    int      width;
    int      height;
    int      count;
} DDGfxSheet;

typedef struct {
    DDGfxSheet chars;    /* 8x8 foreground/text chars */
    DDGfxSheet tiles;    /* 16x16 background tiles */
    DDGfxSheet sprites;  /* 16x16 sprites */
} DDGfxBank;

bool dd_gfx_decode(DDGfxBank *gfx, const DDRomSet *rom);
void dd_gfx_free(DDGfxBank *gfx);

/* Helper: save a decoded sheet as a 24-bit BMP grid for quick inspection */
bool dd_gfx_save_sheet_bmp(const DDGfxSheet *sheet, const uint32_t palette16[16],
                           int cols, const char *bmp_path);

#endif /* DDRAGON_GFX_H */
