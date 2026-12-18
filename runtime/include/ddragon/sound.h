#ifndef DDRAGON_SOUND_H
#define DDRAGON_SOUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ddragon/rom_set.h"
#include "ddragon/cpu6309.h"
#include "tmnt/ym2151.h"

#define DD_SOUND_RATE          55930
#define DD_AUDIO_SAMPLES_FRAME 974   /* ~55930 / 57.44 Hz stereo frames */

typedef struct {
    const uint8_t *rom;
    size_t         rom_size;
    uint32_t       start_addr;
    uint32_t       end_addr;
    uint32_t       pos;
    bool           nibble_hi;
    bool           playing;
    int32_t        signal;
    int32_t        step;
    int32_t        sample_accum;
    int16_t        last_out;
} DDMsm5205;

typedef struct {
    DD6309    cpu;
    uint8_t   ram[0x1000];
    const DDRomSet *rom;

    ym2151    opm;
    int32_t   timer_rem[2];   /* remaining YM2151 clocks; < 0 = stopped */
    uint32_t  busy_until;

    DDMsm5205 adpcm[2];
    uint8_t   latch;
    bool      latch_pending;

    int16_t   audio_buf[DD_AUDIO_SAMPLES_FRAME * 2]; /* interleaved stereo */
    int       audio_samples;
} DDSoundBoard;

void dd_sound_init(DDSoundBoard *s, const DDRomSet *rom);
void dd_sound_reset(DDSoundBoard *s);
void dd_sound_latch_write(DDSoundBoard *s, uint8_t cmd);
void dd_sound_run_frame(DDSoundBoard *s);

#endif /* DDRAGON_SOUND_H */
