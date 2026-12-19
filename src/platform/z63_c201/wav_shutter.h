#ifndef FENESTRA_Z63_WAV_SHUTTER_H
#define FENESTRA_Z63_WAV_SHUTTER_H

#include <stdatomic.h>
#include <stdint.h>

#include "wav_shutter_core.h"

struct FxZ63PortState;

#define FX_Z63_WAV_SHUTTER_FEATURE_ID "wav_shutter"
#define FX_Z63_WAV_SHUTTER_PRESETS 4u

typedef int (*FxZ63WavShutterSink)(const wav_shutter_view *view, uint32_t sound_id);

typedef struct {
    _Atomic uint32_t lock;
    _Atomic uint32_t selected;
    uint8_t *file;
    uint32_t file_bytes;
    wav_shutter_view view;
    wav_shutter_result last_result;
} FxZ63WavShutter;

static inline void fx_z63_wav_shutter_init(FxZ63WavShutter *state)
{
    if (!state)
        return;
    atomic_init(&state->lock, 0u);
    atomic_init(&state->selected, 0u);
    state->file = 0;
    state->file_bytes = 0u;
    state->view.pcm = 0;
    state->view.pcm_bytes = 0u;
    state->view.sample_rate_hz = 0u;
    state->view.frame_count = 0u;
    state->view.duration_ms_floor = 0u;
    state->view.channels = 0u;
    state->view.bytes_per_frame = 0u;
    state->last_result = WAV_SHUTTER_OK;
}

int fx_z63_wav_shutter_allowed(const struct FxZ63PortState *port);
uint32_t fx_z63_wav_shutter_selected(const struct FxZ63PortState *port);
int fx_z63_wav_shutter_select(struct FxZ63PortState *port, uint32_t preset);
void fx_z63_wav_shutter_arm(struct FxZ63PortState *port);
void fx_z63_wav_shutter_rollback(struct FxZ63PortState *port);
void fx_z63_wav_shutter_bind_sink(FxZ63WavShutterSink sink);
/* Attach, before modules start: installs the handlers when the feature is on. */
void fx_z63_wav_shutter_prepare(struct FxZ63PortState *port);
void fx_z63_wav_shutter_boot(struct FxZ63PortState *port);

uint64_t fx_z63_wav_shutter_play(uint64_t sound_id, uint64_t callback,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7);

#endif
