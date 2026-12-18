#ifndef DDRAGON_ROM_SET_H
#define DDRAGON_ROM_SET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *data;
    size_t   size;
    int      file_count;
} DDRomRegion;

typedef struct {
    /* Main CPU (HD6309):
     *   main_fixed:  32 KB mapped at 0x8000-0xFFFF (21j-1)
     *   main_banked: 96+ KB (16 KB banks mapped at 0x4000-0x7FFF: 21j-2, 21j-3, 21j-4)
     */
    DDRomRegion main_fixed;
    DDRomRegion main_banked;

    /* Sub CPU (HD63701 MCU) and Sound CPU (MC6809) */
    DDRomRegion sub_cpu;
    DDRomRegion sound_cpu;

    /* Graphics ROMs */
    DDRomRegion chars;     /* 21j-5: 8x8 4bpp */
    DDRomRegion tiles;     /* 21j-8, 21j-9 (+ 21j-j if present): 16x16 4bpp */
    DDRomRegion sprites;   /* 21j-a .. 21j-h: 16x16 4bpp */

    /* ADPCM sample ROMs & Priority PROM */
    DDRomRegion adpcm1;    /* 21j-6 */
    DDRomRegion adpcm2;    /* 21j-7 */
    DDRomRegion proms;     /* 21j-k */

    char source_path[512];
} DDRomSet;

/* Raw DEFLATE (RFC 1951) decompressor used by the ZIP reader */
bool dd_inflate_raw(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

/* Load Double Dragon MAME ROM set from a .zip file or unpacked directory */
bool dd_romset_load(DDRomSet *rom, const char *path, char *err, size_t err_cap);
void dd_romset_free(DDRomSet *rom);

#endif /* DDRAGON_ROM_SET_H */
