#include "ddragon/gfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint8_t read_bit(const uint8_t *data, size_t total_bits, size_t bit_pos) {
    if (bit_pos >= total_bits) return 0;
    size_t byte_idx = bit_pos >> 3;
    int bit_in_byte = 7 - (int)(bit_pos & 7); /* MAME MSB-first bit numbering */
    return (uint8_t)((data[byte_idx] >> bit_in_byte) & 1u);
}

/* MAME char_layout (8x8, 4bpp, 32 bytes per char):
 *   planeoffset = { 0, 2, 4, 6 }
 *   xoffset     = { 1, 0, 65, 64, 129, 128, 193, 192 }
 *   yoffset     = { 0, 8, 16, 24, 32, 40, 48, 56 }
 *   charincrement = 32 * 8 = 256 bits
 */
static bool decode_chars(DDGfxSheet *out, const DDRomRegion *reg) {
    memset(out, 0, sizeof(*out));
    if (!reg->data || reg->size < 32) return true;

    static const size_t plane_off[4] = { 0, 2, 4, 6 };
    static const size_t x_off[8] = { 1, 0, 65, 64, 129, 128, 193, 192 };

    int count = (int)(reg->size / 32);
    size_t total_bits = reg->size * 8;
    uint8_t *px = (uint8_t *)malloc((size_t)count * 8 * 8);
    if (!px) return false;

    for (int i = 0; i < count; i++) {
        size_t base = (size_t)i * 256;
        uint8_t *dst = px + (size_t)i * 64;
        for (int y = 0; y < 8; y++) {
            size_t yo = (size_t)y * 8;
            for (int x = 0; x < 8; x++) {
                uint8_t c = 0;
                for (int p = 0; p < 4; p++) {
                    c = (uint8_t)((c << 1) | read_bit(reg->data, total_bits,
                                                      base + plane_off[p] + x_off[x] + yo));
                }
                dst[y * 8 + x] = c;
            }
        }
    }

    out->pixels = px;
    out->width = 8;
    out->height = 8;
    out->count = count;
    return true;
}

/* MAME tile_layout (16x16, 4bpp, RGN_FRAC(1,2)):
 *   planeoffset = { RGN_FRAC(1,2)+0, RGN_FRAC(1,2)+4, 0, 4 }
 *   xoffset     = { 3, 2, 1, 0, 131, 130, 129, 128, 259, 258, 257, 256, 387, 386, 385, 384 }
 *   yoffset     = { 0, 8, 16, ..., 120 }
 *   charincrement = 64 * 8 = 512 bits
 */
static bool decode_tiles16(DDGfxSheet *out, const DDRomRegion *reg) {
    memset(out, 0, sizeof(*out));
    if (!reg->data || reg->size < 128) return true;

    size_t half_bits = (reg->size / 2) * 8;
    size_t plane_off[4] = { half_bits + 0, half_bits + 4, 0, 4 };
    static const size_t x_off[16] = {
        3, 2, 1, 0,
        16*8+3, 16*8+2, 16*8+1, 16*8+0,
        32*8+3, 32*8+2, 32*8+1, 32*8+0,
        48*8+3, 48*8+2, 48*8+1, 48*8+0
    };

    int count = (int)((reg->size / 2) / 64);
    size_t total_bits = reg->size * 8;
    uint8_t *px = (uint8_t *)malloc((size_t)count * 16 * 16);
    if (!px) return false;

    for (int i = 0; i < count; i++) {
        size_t base = (size_t)i * 512;
        uint8_t *dst = px + (size_t)i * 256;
        for (int y = 0; y < 16; y++) {
            size_t yo = (size_t)y * 8;
            for (int x = 0; x < 16; x++) {
                uint8_t c = 0;
                for (int p = 0; p < 4; p++) {
                    c = (uint8_t)((c << 1) | read_bit(reg->data, total_bits,
                                                      base + plane_off[p] + x_off[x] + yo));
                }
                dst[y * 16 + x] = c;
            }
        }
    }

    out->pixels = px;
    out->width = 16;
    out->height = 16;
    out->count = count;
    return true;
}

bool dd_gfx_decode(DDGfxBank *gfx, const DDRomSet *rom) {
    memset(gfx, 0, sizeof(*gfx));
    if (!decode_chars(&gfx->chars, &rom->chars)) return false;
    if (!decode_tiles16(&gfx->tiles, &rom->tiles)) { dd_gfx_free(gfx); return false; }
    if (!decode_tiles16(&gfx->sprites, &rom->sprites)) { dd_gfx_free(gfx); return false; }
    return true;
}

void dd_gfx_free(DDGfxBank *gfx) {
    free(gfx->chars.pixels);
    free(gfx->tiles.pixels);
    free(gfx->sprites.pixels);
    memset(gfx, 0, sizeof(*gfx));
}

bool dd_gfx_save_sheet_bmp(const DDGfxSheet *sheet, const uint32_t palette16[16],
                           int cols, const char *bmp_path) {
    if (!sheet || !sheet->pixels || sheet->count <= 0 || cols <= 0) return false;

    int rows = (sheet->count + cols - 1) / cols;
    int img_w = cols * sheet->width;
    int img_h = rows * sheet->height;
    int row_stride = ((img_w * 3 + 3) / 4) * 4;
    uint32_t pixel_bytes = (uint32_t)row_stride * (uint32_t)img_h;
    uint32_t file_size = 54 + pixel_bytes;

    FILE *f = fopen(bmp_path, "wb");
    if (!f) return false;

    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    hdr[2] = (uint8_t)(file_size);
    hdr[3] = (uint8_t)(file_size >> 8);
    hdr[4] = (uint8_t)(file_size >> 16);
    hdr[5] = (uint8_t)(file_size >> 24);
    hdr[10] = 54;
    hdr[14] = 40;
    hdr[18] = (uint8_t)(img_w);
    hdr[19] = (uint8_t)(img_w >> 8);
    hdr[20] = (uint8_t)(img_w >> 16);
    hdr[21] = (uint8_t)(img_w >> 24);
    hdr[22] = (uint8_t)(img_h);
    hdr[23] = (uint8_t)(img_h >> 8);
    hdr[24] = (uint8_t)(img_h >> 16);
    hdr[25] = (uint8_t)(img_h >> 24);
    hdr[26] = 1;
    hdr[28] = 24;
    hdr[34] = (uint8_t)(pixel_bytes);
    hdr[35] = (uint8_t)(pixel_bytes >> 8);
    hdr[36] = (uint8_t)(pixel_bytes >> 16);
    hdr[37] = (uint8_t)(pixel_bytes >> 24);
    fwrite(hdr, 1, sizeof(hdr), f);

    uint8_t *row_buf = (uint8_t *)calloc(1, (size_t)row_stride);
    if (!row_buf) { fclose(f); return false; }

    for (int y = img_h - 1; y >= 0; y--) {
        memset(row_buf, 0, (size_t)row_stride);
        int tr = y / sheet->height;
        int ty = y % sheet->height;
        for (int tc = 0; tc < cols; tc++) {
            int idx = tr * cols + tc;
            if (idx >= sheet->count) continue;
            const uint8_t *tile = sheet->pixels + (size_t)idx * sheet->width * sheet->height + (size_t)ty * sheet->width;
            for (int tx = 0; tx < sheet->width; tx++) {
                uint32_t argb = palette16[tile[tx] & 15];
                int px = tc * sheet->width + tx;
                row_buf[px * 3 + 0] = (uint8_t)(argb & 0xFF);         /* B */
                row_buf[px * 3 + 1] = (uint8_t)((argb >> 8) & 0xFF);  /* G */
                row_buf[px * 3 + 2] = (uint8_t)((argb >> 16) & 0xFF); /* R */
            }
        }
        fwrite(row_buf, 1, (size_t)row_stride, f);
    }

    free(row_buf);
    fclose(f);
    return true;
}
