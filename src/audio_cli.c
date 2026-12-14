/* audio_cli.c - blocking playback for the command-line tool (miniaudio, public domain / MIT-0). */
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include "miniaudio.h"
#include <stdio.h>
void audio_play_blocking(const float *stereo, int frames, int rate);

typedef struct { const float *buf; int frames, pos; } PlayState;

static void cb(ma_device *dev, void *out, const void *in, ma_uint32 n) {
    PlayState *ps = dev->pUserData;
    float *o = out;
    (void)in;
    for (ma_uint32 i = 0; i < n; i++) {
        if (ps->pos < ps->frames) { o[2 * i] = ps->buf[2 * ps->pos]; o[2 * i + 1] = ps->buf[2 * ps->pos + 1]; ps->pos++; }
        else o[2 * i] = o[2 * i + 1] = 0;
    }
}

void audio_play_blocking(const float *stereo, int frames, int rate) {
    PlayState ps = {stereo, frames, 0};
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = rate;
    cfg.dataCallback = cb;
    cfg.pUserData = &ps;
    ma_device dev;
    if (ma_device_init(NULL, &cfg, &dev) != MA_SUCCESS) { fprintf(stderr, "no audio device\n"); return; }
    ma_device_start(&dev);
    while (ps.pos < ps.frames) ma_sleep(50);
    ma_sleep(200);
    ma_device_uninit(&dev);
}
