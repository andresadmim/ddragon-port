#include "ddragon/machine.h"
#include <string.h>

static void draw_tile_16(uint32_t *fb, const DDGfxSheet *sheet, int code,
                         const uint32_t *pal16, int sx, int sy,
                         bool flipx, bool flipy, bool transparent0) {
    if (!sheet->pixels || sheet->count <= 0) return;
    code = ((code % sheet->count) + sheet->count) % sheet->count;
    const uint8_t *src = sheet->pixels + (size_t)code * 256;

    for (int y = 0; y < 16; y++) {
        int dy = sy + y;
        if (dy < 0 || dy >= DD_SCREEN_H) continue;
        int ty = flipy ? (15 - y) : y;
        for (int x = 0; x < 16; x++) {
            int dx = sx + x;
            if (dx < 0 || dx >= DD_SCREEN_W) continue;
            int tx = flipx ? (15 - x) : x;
            uint8_t px = src[ty * 16 + tx];
            if (transparent0 && px == 0) continue;
            fb[dy * DD_SCREEN_W + dx] = pal16[px & 15];
        }
    }
}

static void draw_char_8(uint32_t *fb, const DDGfxSheet *sheet, int code,
                        const uint32_t *pal16, int sx, int sy) {
    if (!sheet->pixels || sheet->count <= 0) return;
    code = ((code % sheet->count) + sheet->count) % sheet->count;
    const uint8_t *src = sheet->pixels + (size_t)code * 64;

    for (int y = 0; y < 8; y++) {
        int dy = sy + y;
        if (dy < 0 || dy >= DD_SCREEN_H) continue;
        for (int x = 0; x < 8; x++) {
            int dx = sx + x;
            if (dx < 0 || dx >= DD_SCREEN_W) continue;
            uint8_t px = src[y * 8 + x];
            if (px == 0) continue;
            fb[dy * DD_SCREEN_W + dx] = pal16[px & 15];
        }
    }
}

void dd_video_render_frame(DDMachine *m) {
    /* 1. Clear framebuffer with backdrop color */
    uint32_t bg_col = m->palette_argb[0];
    for (int i = 0; i < DD_SCREEN_W * DD_SCREEN_H; i++) {
        m->framebuffer[i] = bg_col;
    }

    /* 2. Background 32x32 map of 16x16 tiles (bg_vram: 4 pages of 16x16 tiles, 2 bytes each)
     *    Technos Double Dragon background palette lives at entries 256..383 (8 palettes x 16 colors).
     */
    if (m->gfx.tiles.count > 0) {
        int scx = (int)(m->scroll_x & 0x1FF);
        int scy = (int)(m->scroll_y & 0x1FF);
        for (int ty = 0; ty < 16; ty++) {
            for (int tx = 0; tx < 17; tx++) {
                int map_x = ((tx * 16 + scx) >> 4) & 31;
                int map_y = ((ty * 16 + scy) >> 4) & 31;
                int tile_index = (map_x & 0x0F) | ((map_y & 0x0F) << 4)
                               | ((map_x & 0x10) << 4) | ((map_y & 0x10) << 5);
                int idx = tile_index * 2;
                uint8_t attr = m->bg_vram[idx & 0x7FF];
                uint8_t lo   = m->bg_vram[(idx + 1) & 0x7FF];
                int code = lo | ((attr & 0x07) << 8);
                int color = (attr >> 3) & 0x07;
                bool flipx = (attr & 0x40) != 0;
                bool flipy = (attr & 0x80) != 0;
                int sx = tx * 16 - (scx & 15);
                int sy = ty * 16 - (scy & 15);
                draw_tile_16(m->framebuffer, &m->gfx.tiles, code,
                             &m->palette_argb[256 + color * 16], sx, sy, flipx, flipy, false);
            }
        }
    }

    /* 3. Hardware Sprites (Double Dragon: 5 bytes per entry in sprite_ram)
     *    src[0]: Y position (sy = 240 - src[0])
     *    src[1]: attr:
     *              bit 7 (0x80): enable
     *              bit 5 (0x20): 2x width  (32x16)
     *              bit 4 (0x10): 2x height (16x32)
     *              bit 3 (0x08): flip Y
     *              bit 2 (0x04): flip X
     *              bit 0 (0x01): X bit 8
     *    src[2]: bits 4..6 = palette (0..7), bits 0..3 = code high (bits 8..11)
     *    src[3]: code low (bits 0..7)
     *    src[4]: X position (sx = 240 - src[4] + ((attr & 1) ? -256 : 0))
     */
    if (m->gfx.sprites.count > 0) {
        for (int off = 0; off + 4 < 0x0800; off += 5) {
            uint8_t sy_raw = m->sprite_ram[off + 0];
            uint8_t attr   = m->sprite_ram[off + 1];
            uint8_t b2     = m->sprite_ram[off + 2];
            uint8_t b3     = m->sprite_ram[off + 3];
            uint8_t sx_raw = m->sprite_ram[off + 4];
            if ((attr & 0x80) == 0) continue;

            int code = b3 | ((b2 & 0x0F) << 8);
            int color = (b2 >> 4) & 0x07;
            bool flipy = (attr & 0x04) != 0;
            bool flipx = (attr & 0x08) != 0;
            int w_tiles = (attr & 0x20) ? 2 : 1;
            int h_tiles = (attr & 0x10) ? 2 : 1;
            int sx = 240 - (int)sx_raw + ((attr & 0x02) ? 256 : 0);
            int sy = 240 - (int)sy_raw - (h_tiles - 1) * 16;

            for (int dy = 0; dy < h_tiles; dy++) {
                for (int dx = 0; dx < w_tiles; dx++) {
                    int sub_code = code + dy + (dx * h_tiles);
                    int px = sx + (flipx ? (w_tiles - 1 - dx) : dx) * 16;
                    int py = sy + (flipy ? (h_tiles - 1 - dy) : dy) * 16;
                    draw_tile_16(m->framebuffer, &m->gfx.sprites, sub_code,
                                 &m->palette_argb[128 + color * 16], px, py, flipx, flipy, true);
                }
            }
        }
    }

    /* 4. Foreground 32x32 8x8 chars (fg_vram: 2 bytes per char, colors 0..127) */
    if (m->gfx.chars.count > 0) {
        for (int cy = 0; cy < 30; cy++) {
            for (int cx = 0; cx < 32; cx++) {
                int idx = (cy * 32 + cx) * 2;
                uint8_t attr = m->fg_vram[idx];
                uint8_t lo   = m->fg_vram[idx + 1];
                int code = lo | ((attr & 0x07) << 8);
                int color = (attr >> 5) & 0x07;
                draw_char_8(m->framebuffer, &m->gfx.chars, code,
                            &m->palette_argb[color * 16], cx * 8, cy * 8);
            }
        }
    }
}
