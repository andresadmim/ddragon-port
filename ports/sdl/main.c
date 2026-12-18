#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "ddragon/machine.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    MODE_GFX_ATLAS = 0,
    MODE_LIVE_CPU  = 1
} AppMode;

static const uint32_t PREVIEW_PALETTES[3][16] = {
    { 0xFF141824, 0xFF282838, 0xFF405070, 0xFF6080B0,
      0xFF90B8E8, 0xFFD8ECFF, 0xFF482818, 0xFF884828,
      0xFFD08040, 0xFFF8C078, 0xFF286028, 0xFF58A848,
      0xFFA02020, 0xFFE84838, 0xFFE8C828, 0xFFFFFFFF },
    { 0xFF000000, 0xFF111111, 0xFF222222, 0xFF333333,
      0xFF444444, 0xFF555555, 0xFF666666, 0xFF777777,
      0xFF888888, 0xFF999999, 0xFFAAAAAA, 0xFFBBBBBB,
      0xFFCCCCCC, 0xFFDDDDDD, 0xFFEEEEEE, 0xFFFFFFFF },
    { 0xFF0A0A14, 0xFF203060, 0xFF0080C0, 0xFF00D0FF,
      0xFF006040, 0xFF00C060, 0xFF80FF40, 0xFFFFFF00,
      0xFF804000, 0xFFFF8000, 0xFFC00040, 0xFFFF3080,
      0xFF7020A0, 0xFFC060FF, 0xFFE0C0FF, 0xFFFFFFFF }
};

static void render_waiting_screen(uint32_t *fb) {
    for (int y = 0; y < DD_SCREEN_H; y++) {
        for (int x = 0; x < DD_SCREEN_W; x++) {
            uint8_t r = (uint8_t)(16 + (y * 24) / DD_SCREEN_H);
            uint8_t g = (uint8_t)(20 + (x * 16) / DD_SCREEN_W);
            uint8_t b = (uint8_t)(38 + (y * 40) / DD_SCREEN_H);
            bool border = (x < 4 || x >= DD_SCREEN_W - 4 || y < 4 || y >= DD_SCREEN_H - 4);
            fb[y * DD_SCREEN_W + x] = border ? 0xFFE8A830u
                                            : (0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b);
        }
    }
}

static void render_atlas_view(const DDMachine *m, uint32_t *fb, int layer, int scroll_row, int pal_idx) {
    const DDGfxSheet *sheet = (layer == 0) ? &m->gfx.chars
                            : (layer == 1) ? &m->gfx.tiles
                                           : &m->gfx.sprites;
    const uint32_t *pal = (pal_idx < 3) ? PREVIEW_PALETTES[pal_idx]
                                        : &m->palette_argb[((pal_idx - 3) * 16) & 511];

    for (int i = 0; i < DD_SCREEN_W * DD_SCREEN_H; i++) fb[i] = 0xFF141824u;
    if (!sheet->pixels || sheet->count <= 0) return;

    int cols = DD_SCREEN_W / sheet->width;
    int rows = DD_SCREEN_H / sheet->height;
    int max_row = (sheet->count + cols - 1) / cols - rows;
    if (max_row < 0) max_row = 0;
    if (scroll_row < 0) scroll_row = 0;
    if (scroll_row > max_row) scroll_row = max_row;

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            int idx = (scroll_row + r) * cols + c;
            if (idx >= sheet->count) continue;
            const uint8_t *src = sheet->pixels + (size_t)idx * sheet->width * sheet->height;
            for (int ty = 0; ty < sheet->height; ty++) {
                int dy = r * sheet->height + ty;
                for (int tx = 0; tx < sheet->width; tx++) {
                    int dx = c * sheet->width + tx;
                    fb[dy * DD_SCREEN_W + dx] = pal[src[ty * sheet->width + tx] & 15];
                }
            }
        }
    }
}

static bool try_load_rom(DDMachine *m, bool *loaded, const char *path, char *status, size_t cap) {
    if (*loaded) {
        dd_machine_free(m);
        *loaded = false;
    }
    char err[256] = {0};
    if (dd_machine_init(m, path, err, sizeof(err))) {
        *loaded = true;
        snprintf(status, cap, "ROM OK (%d chars, %d tiles, %d sprites)",
                 m->gfx.chars.count, m->gfx.tiles.count, m->gfx.sprites.count);
        return true;
    }
    snprintf(status, cap, "%s", err);
    return false;
}

static void add_gamepad_slot(SDL_Gamepad *pads[2], SDL_JoystickID id) {
    for (int i = 0; i < 2; i++) {
        if (pads[i] && SDL_GetGamepadID(pads[i]) == id) return;
    }
    for (int i = 0; i < 2; i++) {
        if (!pads[i]) {
            pads[i] = SDL_OpenGamepad(id);
            return;
        }
    }
}

static void remove_gamepad_slot(SDL_Gamepad *pads[2], SDL_JoystickID id) {
    for (int i = 0; i < 2; i++) {
        if (pads[i] && SDL_GetGamepadID(pads[i]) == id) {
            SDL_CloseGamepad(pads[i]);
            pads[i] = NULL;
        }
    }
}

static void poll_gamepad(SDL_Gamepad *gp, uint8_t *dir_btn, uint8_t *start_port, uint8_t start_mask,
                         uint8_t *coin_port, uint8_t coin_mask, uint8_t *kick_port, uint8_t kick_mask) {
    if (!gp) return;
    const int deadzone = 8000;
    int lx = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTX);
    int ly = SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFTY);

    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > deadzone)  *dir_btn &= (uint8_t)~0x01;
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_LEFT)  || lx < -deadzone) *dir_btn &= (uint8_t)~0x02;
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_UP)    || ly < -deadzone) *dir_btn &= (uint8_t)~0x04;
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_DPAD_DOWN)  || ly > deadzone)  *dir_btn &= (uint8_t)~0x08;
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_SOUTH)) *dir_btn    &= (uint8_t)~0x10; /* A: Punch */
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_EAST))  *dir_btn    &= (uint8_t)~0x20; /* B: Jump */
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_WEST))  *kick_port  &= (uint8_t)~kick_mask;  /* X: Kick */
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_START)) *start_port &= (uint8_t)~start_mask; /* Start */
    if (SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_BACK))  *coin_port  &= (uint8_t)~coin_mask;  /* Coin */
}

static void draw_crt_scanlines(SDL_Renderer *ren, const SDL_FRect *dst) {
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    float line_h = dst->h / (float)DD_SCREEN_H;
    float bar_h = line_h * 0.40f;
    if (bar_h < 1.0f) bar_h = 1.0f;

    /* Subtle dark scanlines for each of the 240 arcade raster lines */
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 96);
    for (int y = 0; y < DD_SCREEN_H; y++) {
        SDL_FRect bar = { dst->x, dst->y + (float)y * line_h + (line_h - bar_h), dst->w, bar_h };
        SDL_RenderFillRect(ren, &bar);
    }

    /* Subtle CRT bezel frame */
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 140);
    SDL_FRect top = { dst->x, dst->y, dst->w, 2.0f };
    SDL_FRect bot = { dst->x, dst->y + dst->h - 2.0f, dst->w, 2.0f };
    SDL_RenderFillRect(ren, &top);
    SDL_RenderFillRect(ren, &bot);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}

int main(int argc, char **argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        return 1;
    }

    SDL_AudioSpec want = { SDL_AUDIO_S16, 2, DD_SOUND_RATE };
    SDL_AudioStream *audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, NULL, NULL);
    if (audio) {
        SDL_ResumeAudioStreamDevice(audio);
    }

    SDL_Gamepad *pads[2] = { NULL, NULL };
    int gp_count = 0;
    SDL_JoystickID *gp_ids = SDL_GetGamepads(&gp_count);
    if (gp_ids) {
        for (int i = 0; i < gp_count; i++) add_gamepad_slot(pads, gp_ids[i]);
        SDL_free(gp_ids);
    }

    SDL_Window *win = SDL_CreateWindow(
        "Double Dragon Port — Arrastra ddragon.zip aqui",
        DD_SCREEN_W * 3, DD_SCREEN_H * 3, SDL_WINDOW_RESIZABLE);
    if (!win) {
        if (audio) SDL_DestroyAudioStream(audio);
        SDL_Quit();
        return 1;
    }

    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    SDL_SetRenderVSync(ren, 1);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING,
                                         DD_SCREEN_W, DD_SCREEN_H);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_NEAREST);

    DDMachine *m = (DDMachine *)calloc(1, sizeof(DDMachine));
    uint32_t *view_fb = (uint32_t *)calloc(DD_SCREEN_W * DD_SCREEN_H, sizeof(uint32_t));
    bool loaded = false;
    char status[256] = "Arrastra ddragon.zip sobre la ventana";

    if (argc >= 2) {
        try_load_rom(m, &loaded, argv[1], status, sizeof(status));
    } else {
        const char *base = SDL_GetBasePath();
        char candidate[512];
        if (base) {
            snprintf(candidate, sizeof(candidate), "%sddragon.zip", base);
            try_load_rom(m, &loaded, candidate, status, sizeof(status));
        }
        if (!loaded) {
            try_load_rom(m, &loaded, "ddragon.zip", status, sizeof(status));
        }
    }

    AppMode mode = MODE_LIVE_CPU;
    int atlas_layer = 2;
    int atlas_row = 0;
    int pal_idx = 0;
    bool running = true;
    bool fullscreen = false;
    bool crt_mode = false;
    bool integer_scale = true;
    uint64_t title_tick = 0;
    const uint64_t frame_ns = 17409470ull; /* 57.44 Hz arcade refresh */
    uint64_t next_frame_ns = SDL_GetTicksNS();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
                add_gamepad_slot(pads, ev.gdevice.which);
            } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
                remove_gamepad_slot(pads, ev.gdevice.which);
            } else if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data) {
                if (try_load_rom(m, &loaded, ev.drop.data, status, sizeof(status))) {
                    atlas_row = 0;
                }
            } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                switch (ev.key.key) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_TAB:    mode = (mode == MODE_GFX_ATLAS) ? MODE_LIVE_CPU : MODE_GFX_ATLAS; break;
                    case SDLK_F2:     crt_mode = !crt_mode; break;
                    case SDLK_F3:     integer_scale = !integer_scale; break;
                    case SDLK_F5:     if (loaded) dd_machine_reset(m); break;
                    case SDLK_F6:     if (loaded) m->use_recomp = !m->use_recomp; break;
                    case SDLK_F11:
                        fullscreen = !fullscreen;
                        SDL_SetWindowFullscreen(win, fullscreen);
                        break;
                    default: break;
                }
                if (mode == MODE_GFX_ATLAS) {
                    switch (ev.key.key) {
                        case SDLK_1:        atlas_layer = 0; atlas_row = 0; break;
                        case SDLK_2:        atlas_layer = 1; atlas_row = 0; break;
                        case SDLK_3:        atlas_layer = 2; atlas_row = 0; break;
                        case SDLK_UP:       if (atlas_row > 0) atlas_row--; break;
                        case SDLK_DOWN:     atlas_row++; break;
                        case SDLK_PAGEUP:   atlas_row = (atlas_row > 10) ? atlas_row - 10 : 0; break;
                        case SDLK_PAGEDOWN: atlas_row += 10; break;
                        case SDLK_P:        pal_idx = (pal_idx + 1) % 35; break;
                        default: break;
                    }
                }
            }
        }

        /* Poll keyboard + up to 2 gamepads (exact MAME ddragon port layout) */
        if (loaded && mode == MODE_LIVE_CPU) {
            const bool *ks = SDL_GetKeyboardState(NULL);
            uint8_t p1 = 0xFF;
            if (ks[SDL_SCANCODE_RIGHT]) p1 &= (uint8_t)~0x01;
            if (ks[SDL_SCANCODE_LEFT])  p1 &= (uint8_t)~0x02;
            if (ks[SDL_SCANCODE_UP])    p1 &= (uint8_t)~0x04;
            if (ks[SDL_SCANCODE_DOWN])  p1 &= (uint8_t)~0x08;
            if (ks[SDL_SCANCODE_Z])     p1 &= (uint8_t)~0x10;
            if (ks[SDL_SCANCODE_X])     p1 &= (uint8_t)~0x20;
            if (ks[SDL_SCANCODE_1] || ks[SDL_SCANCODE_RETURN]) p1 &= (uint8_t)~0x40;
            if (ks[SDL_SCANCODE_2])     p1 &= (uint8_t)~0x80;

            uint8_t p2 = 0xFF;
            if (ks[SDL_SCANCODE_D])     p2 &= (uint8_t)~0x01;
            if (ks[SDL_SCANCODE_A])     p2 &= (uint8_t)~0x02;
            if (ks[SDL_SCANCODE_W])     p2 &= (uint8_t)~0x04;
            if (ks[SDL_SCANCODE_S])     p2 &= (uint8_t)~0x08;
            if (ks[SDL_SCANCODE_J])     p2 &= (uint8_t)~0x10;
            if (ks[SDL_SCANCODE_K])     p2 &= (uint8_t)~0x20;
            if (ks[SDL_SCANCODE_5])     p2 &= (uint8_t)~0x40;
            if (ks[SDL_SCANCODE_6])     p2 &= (uint8_t)~0x80;

            uint8_t ex = 0xFF;
            if (ks[SDL_SCANCODE_9])     ex &= (uint8_t)~0x01;
            if (ks[SDL_SCANCODE_C])     ex &= (uint8_t)~0x02;
            if (ks[SDL_SCANCODE_L])     ex &= (uint8_t)~0x04;

            poll_gamepad(pads[0], &p1, &p1, 0x40, &p2, 0x40, &ex, 0x02);
            poll_gamepad(pads[1], &p2, &p1, 0x80, &p2, 0x80, &ex, 0x04);

            m->port_p1 = p1;
            m->port_p2 = p2;
            m->port_extra = ex;
        }

        if (!loaded) {
            render_waiting_screen(view_fb);
        } else if (mode == MODE_LIVE_CPU) {
            dd_machine_run_frame(m);
            memcpy(view_fb, m->framebuffer, DD_SCREEN_W * DD_SCREEN_H * sizeof(uint32_t));
            if (audio && m->sound.audio_samples > 0) {
                if (SDL_GetAudioStreamQueued(audio) < (int)(sizeof(m->sound.audio_buf) * 4)) {
                    SDL_PutAudioStreamData(audio, m->sound.audio_buf,
                                           m->sound.audio_samples * 2 * (int)sizeof(int16_t));
                }
            }
        } else {
            render_atlas_view(m, view_fb, atlas_layer, atlas_row, pal_idx);
        }

        uint64_t now = SDL_GetTicks();
        if (now - title_tick > 250) {
            title_tick = now;
            int connected = (pads[0] ? 1 : 0) + (pads[1] ? 1 : 0);
            char title[320];
            if (!loaded) {
                snprintf(title, sizeof(title), "Double Dragon Port — %s", status);
            } else if (mode == MODE_LIVE_CPU) {
                snprintf(title, sizeof(title),
                         "Double Dragon [%s%s%s] Pad:%d | F2:CRT F3:Int F6:CPU F11:Full",
                         m->use_recomp ? "RECOMP-C" : "INTERP",
                         crt_mode ? " CRT" : "",
                         integer_scale ? " INT" : " FIT",
                         connected);
            } else {
                const char *lname = (atlas_layer == 0) ? "Chars 8x8"
                                  : (atlas_layer == 1) ? "Tiles 16x16"
                                                       : "Sprites 16x16";
                snprintf(title, sizeof(title),
                         "Double Dragon [ATLAS: %s] Row:%d Pal:%d | 1/2/3:Capa Tab:Juego P:Paleta",
                         lname, atlas_row, pal_idx);
            }
            SDL_SetWindowTitle(win, title);
        }

        SDL_UpdateTexture(tex, NULL, view_fb, DD_SCREEN_W * (int)sizeof(uint32_t));
        SDL_SetRenderDrawColor(ren, 8, 10, 16, 255);
        SDL_RenderClear(ren);

        int ww = 0, wh = 0;
        SDL_GetWindowSizeInPixels(win, &ww, &wh);
        int src_y = (mode == MODE_LIVE_CPU && loaded) ? 16 : 0;
        int src_h = (mode == MODE_LIVE_CPU && loaded) ? 224 : DD_SCREEN_H;
        SDL_FRect src = { 0.0f, (float)src_y, (float)DD_SCREEN_W, (float)src_h };

        float scale = (float)ww / DD_SCREEN_W;
        if ((float)wh / src_h < scale) scale = (float)wh / src_h;
        if (integer_scale && scale >= 1.0f) {
            scale = floorf(scale);
        }
        SDL_FRect dst = {
            floorf((ww - DD_SCREEN_W * scale) * 0.5f),
            floorf((wh - src_h * scale) * 0.5f),
            DD_SCREEN_W * scale,
            src_h * scale
        };
        SDL_RenderTexture(ren, tex, &src, &dst);
        if (crt_mode && mode == MODE_LIVE_CPU) {
            draw_crt_scanlines(ren, &dst);
        }
        SDL_RenderPresent(ren);

        /* Pace to exact 57.44 Hz regardless of monitor refresh rate */
        next_frame_ns += frame_ns;
        uint64_t now_ns = SDL_GetTicksNS();
        if (next_frame_ns > now_ns) {
            SDL_DelayPrecise(next_frame_ns - now_ns);
        } else if (now_ns - next_frame_ns > frame_ns * 4) {
            next_frame_ns = now_ns;
        }
    }

    for (int i = 0; i < 2; i++) {
        if (pads[i]) SDL_CloseGamepad(pads[i]);
    }
    if (audio) SDL_DestroyAudioStream(audio);
    if (loaded) dd_machine_free(m);
    free(m);
    free(view_fb);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
