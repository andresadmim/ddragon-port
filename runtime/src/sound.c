#include "ddragon/sound.h"
#include <string.h>

/* OKI MSM5205 4-bit ADPCM tables */
static const int8_t MSM_INDEX_SHIFT[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t MSM_DIFF_LOOKUP[49] = {
    16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
    73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552
};

static void msm_reset(DDMsm5205 *m) {
    m->playing = false;
    m->signal = 0;
    m->step = 0;
    m->nibble_hi = true;
    m->sample_accum = 0;
    m->last_out = 0;
}

static int16_t msm_clock_nibble(DDMsm5205 *m, uint8_t nib) {
    int32_t ss = MSM_DIFF_LOOKUP[m->step];
    int32_t delta = ss >> 3;
    if (nib & 1) delta += ss >> 2;
    if (nib & 2) delta += ss >> 1;
    if (nib & 4) delta += ss;
    if (nib & 8) delta = -delta;

    m->signal += delta;
    if (m->signal > 2047) m->signal = 2047;
    if (m->signal < -2048) m->signal = -2048;

    m->step += MSM_INDEX_SHIFT[nib & 7];
    if (m->step < 0) m->step = 0;
    if (m->step > 48) m->step = 48;

    m->last_out = (int16_t)(m->signal << 4);
    return m->last_out;
}

static int16_t msm_step_sample(DDMsm5205 *m) {
    if (!m->playing || !m->rom || m->rom_size == 0) return 0;
    /* ~8 kHz ADPCM clocked out of 55930 Hz (~1 nibble every 7 output samples) */
    m->sample_accum += 8000;
    if (m->sample_accum >= DD_SOUND_RATE) {
        m->sample_accum -= DD_SOUND_RATE;
        if (m->pos >= m->end_addr || m->pos >= m->rom_size) {
            m->playing = false;
            m->last_out = 0;
            return 0;
        }
        uint8_t b = m->rom[m->pos];
        uint8_t nib = m->nibble_hi ? (uint8_t)(b >> 4) : (uint8_t)(b & 0x0F);
        m->nibble_hi = !m->nibble_hi;
        if (m->nibble_hi) m->pos++;
        msm_clock_nibble(m, nib);
    }
    return m->last_out;
}

/* YM2151 host callbacks */
static void opm_set_timer(void *host, int timer, int32_t clocks) {
    DDSoundBoard *s = (DDSoundBoard *)host;
    s->timer_rem[timer & 1] = clocks;
}

static void opm_set_busy_end(void *host, uint32_t clocks) {
    DDSoundBoard *s = (DDSoundBoard *)host;
    s->busy_until = s->opm.total_clocks + clocks;
}

static bool opm_is_busy(void *host) {
    DDSoundBoard *s = (DDSoundBoard *)host;
    return s->opm.total_clocks < s->busy_until;
}

static void opm_update_irq(void *host, bool asserted) {
    DDSoundBoard *s = (DDSoundBoard *)host;
    if (asserted) {
        dd_cpu_firq(&s->cpu);
    }
}

/* Sound MC6809 memory map (ddragon_sound_map):
 *   0x0000 - 0x0FFF : RAM
 *   0x1000          : sound latch read
 *   0x1800          : ADPCM status read
 *   0x2800 - 0x2801 : YM2151 read/write
 *   0x3800 - 0x3807 : Dual MSM5205 ADPCM control
 *   0x8000 - 0xFFFF : 32 KB ROM (21j-0-1)
 */
static uint8_t sound_read8(void *ctx, uint16_t addr) {
    DDSoundBoard *s = (DDSoundBoard *)ctx;
    if (addr < 0x1000) return s->ram[addr];
    if (addr == 0x1000) {
        s->latch_pending = false;
        return s->latch;
    }
    if (addr == 0x1800) {
        uint8_t st = 0;
        if (s->adpcm[0].playing) st |= 0x01;
        if (s->adpcm[1].playing) st |= 0x02;
        return st;
    }
    if (addr == 0x2800 || addr == 0x2801) {
        return ym2151_read(&s->opm, addr & 1);
    }
    if (addr >= 0x8000 && s->rom && s->rom->sound_cpu.data) {
        size_t off = (size_t)(addr - 0x8000);
        if (off < s->rom->sound_cpu.size) return s->rom->sound_cpu.data[off];
    }
    return 0xFF;
}

static void sound_write8(void *ctx, uint16_t addr, uint8_t val) {
    DDSoundBoard *s = (DDSoundBoard *)ctx;
    if (addr < 0x1000) {
        s->ram[addr] = val;
        return;
    }
    if (addr == 0x2800 || addr == 0x2801) {
        ym2151_write(&s->opm, addr & 1, val);
        return;
    }
    if (addr >= 0x3800 && addr <= 0x3807) {
        int off = addr - 0x3800;
        int ch = off & 1;
        DDMsm5205 *m = &s->adpcm[ch];
        switch (off >> 1) {
            case 3: /* 0x3806 / 0x3807: reset / stop */
                msm_reset(m);
                break;
            case 2: /* 0x3804 / 0x3805: start address */
                m->start_addr = (uint32_t)(val & 0x7Fu) << 9;
                m->pos = m->start_addr;
                break;
            case 1: /* 0x3802 / 0x3803: end address */
                m->end_addr = (uint32_t)(val & 0x7Fu) << 9;
                break;
            case 0: /* 0x3800 / 0x3801: start playback */
                m->pos = m->start_addr;
                m->nibble_hi = true;
                m->signal = 0;
                m->step = 0;
                m->playing = (m->end_addr > m->start_addr);
                break;
        }
        return;
    }
}

void dd_sound_init(DDSoundBoard *s, const DDRomSet *rom) {
    memset(s, 0, sizeof(*s));
    s->rom = rom;
    s->adpcm[0].rom = rom->adpcm1.data;
    s->adpcm[0].rom_size = rom->adpcm1.size;
    s->adpcm[1].rom = rom->adpcm2.data;
    s->adpcm[1].rom_size = rom->adpcm2.size;

    s->opm.host = s;
    s->opm.set_timer = opm_set_timer;
    s->opm.set_busy_end = opm_set_busy_end;
    s->opm.is_busy = opm_is_busy;
    s->opm.update_irq = opm_update_irq;
    ym2151_init(&s->opm);

    dd_cpu_init(&s->cpu, sound_read8, sound_write8, s);
    dd_sound_reset(s);
}

void dd_sound_reset(DDSoundBoard *s) {
    memset(s->ram, 0, sizeof(s->ram));
    s->latch = 0;
    s->latch_pending = false;
    s->timer_rem[0] = -1;
    s->timer_rem[1] = -1;
    s->busy_until = 0;
    ym2151_reset(&s->opm);
    msm_reset(&s->adpcm[0]);
    msm_reset(&s->adpcm[1]);
    dd_cpu_reset(&s->cpu);
}

void dd_sound_latch_write(DDSoundBoard *s, uint8_t cmd) {
    s->latch = cmd;
    s->latch_pending = true;
    dd_cpu_irq(&s->cpu);
}

static inline int16_t clamp16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

void dd_sound_run_frame(DDSoundBoard *s) {
    /* 1.5 MHz MC6809 sound CPU (~26,114 cycles/frame) interleaved with 974 YM2151 samples */
    const int total_samples = DD_AUDIO_SAMPLES_FRAME;
    const int cpu_per_sample = 27;

    for (int i = 0; i < total_samples; i++) {
        int cyc = 0;
        while (cyc < cpu_per_sample) {
            cyc += dd_cpu_step(&s->cpu);
        }

        /* Advance YM2151 by 64 chip clocks (1 sample) and check Timer A / B */
        s->opm.total_clocks += 64;
        for (int t = 0; t < 2; t++) {
            if (s->timer_rem[t] >= 0) {
                s->timer_rem[t] -= 64;
                if (s->timer_rem[t] <= 0) {
                    s->timer_rem[t] = -1;
                    ym2151_timer_expired(&s->opm, t);
                }
            }
        }

        int32_t fm[2] = { 0, 0 };
        ym2151_generate(&s->opm, fm);

        int32_t pcm = (int32_t)msm_step_sample(&s->adpcm[0]) +
                      (int32_t)msm_step_sample(&s->adpcm[1]);

        s->audio_buf[i * 2 + 0] = clamp16(fm[0] + (pcm >> 1));
        s->audio_buf[i * 2 + 1] = clamp16(fm[1] + (pcm >> 1));
    }
    s->audio_samples = total_samples;
}
