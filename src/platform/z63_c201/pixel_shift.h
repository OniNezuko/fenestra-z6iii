#ifndef FENESTRA_Z63_PIXEL_SHIFT_H
#define FENESTRA_Z63_PIXEL_SHIFT_H

#include <stdatomic.h>
#include <stdint.h>
#include "nefx_merge_core.h"

struct FxZ63PortState;

#define FX_Z63_PIXEL_MAX_FRAMES 32u
#define FX_Z63_PIXEL_PATH_BYTES 128u
#define FX_Z63_PIXEL_BINDING "camera.photo.pixel_shift"
#define FX_Z63_PIXEL_FEATURE_ID "pixel_shift_merge"   /* what the gate matches */

enum {
    FX_Z63_PIXEL_TEXT_BASE = 3600u,
    FX_Z63_PIXEL_TEXT_ROW,
    FX_Z63_PIXEL_TEXT_TITLE,
    FX_Z63_PIXEL_TEXT_SIZE,
    FX_Z63_PIXEL_TEXT_SELECT,
    FX_Z63_PIXEL_TEXT_RESCAN,
    FX_Z63_PIXEL_TEXT_MERGE,
    FX_Z63_PIXEL_TEXT_STATUS,
    FX_Z63_PIXEL_TEXT_BACK,
    FX_Z63_PIXEL_TEXT_EMPTY,
    FX_Z63_PIXEL_TEXT_PSM_NEWEST,      /* built-in psmerge engine rows */
    FX_Z63_PIXEL_TEXT_PSM_ALL,
    FX_Z63_PIXEL_TEXT_FRAME_BASE = FX_Z63_PIXEL_TEXT_BASE + 16u,
    FX_Z63_PIXEL_TEXT_END = FX_Z63_PIXEL_TEXT_FRAME_BASE + FX_Z63_PIXEL_MAX_FRAMES
};

enum {
    FX_Z63_PIXEL_MERGE_IDLE = 0u,
    FX_Z63_PIXEL_MERGE_RUNNING,
    FX_Z63_PIXEL_MERGE_DONE,
    FX_Z63_PIXEL_MERGE_FAILED,
    FX_Z63_PIXEL_MERGE_CANCELLED
};

typedef struct {
    char path[FX_Z63_PIXEL_PATH_BYTES];
    uint64_t bytes;
} FxZ63PixelFrame;

typedef int (*FxZ63PixelShiftRunner)(struct FxZ63PortState *, void *);

typedef struct {
    _Atomic uint32_t busy, cancel, group_size, selected_mask, merge_state;
    _Atomic uint32_t last_result, last_status, progress_staged, progress_total;
    uint32_t frame_count, scanned;
    FxZ63PixelFrame frames[FX_Z63_PIXEL_MAX_FRAMES];
    uint16_t size_text[32], select_text[40], status_text[80];
    uint16_t frame_text[FX_Z63_PIXEL_MAX_FRAMES][64];
    FxZ63PixelShiftRunner runner;
    void *runner_ctx;
    nefx_workspace workspace;
} FxZ63PixelShift;

static inline void fx_z63_pixel_shift_init(FxZ63PixelShift *state) {
    if (!state) return;
    atomic_init(&state->busy, 0u);
    atomic_init(&state->cancel, 0u);
    atomic_init(&state->group_size, 4u);
    atomic_init(&state->selected_mask, 0u);
    atomic_init(&state->merge_state, FX_Z63_PIXEL_MERGE_IDLE);
    atomic_init(&state->last_result, 0u);
    atomic_init(&state->last_status, 0u);
    atomic_init(&state->progress_staged, 0u);
    atomic_init(&state->progress_total, 0u);
}

void fx_z63_pixel_shift_reset(struct FxZ63PortState *port);
int fx_z63_pixel_shift_allowed(const struct FxZ63PortState *port);
uint32_t fx_z63_pixel_shift_size(const struct FxZ63PortState *port);
uint32_t fx_z63_pixel_shift_selected(const struct FxZ63PortState *port);
int fx_z63_pixel_shift_cycle_size(struct FxZ63PortState *port);
int fx_z63_pixel_shift_toggle(struct FxZ63PortState *port, uint32_t index);
int fx_z63_pixel_shift_clear(struct FxZ63PortState *port);
int fx_z63_pixel_shift_group_valid(const struct FxZ63PortState *port, uint32_t *count);
int fx_z63_pixel_shift_set_frames(struct FxZ63PortState *port,
                                  const char *const *paths, const uint64_t *bytes,
                                  uint32_t count);
int fx_z63_pixel_shift_scan(struct FxZ63PortState *port);
int fx_z63_pixel_shift_on_complete(struct FxZ63PortState *port, uint32_t status);
int fx_z63_pixel_shift_output_path(const char *input, char *out, uint32_t capacity);
nefx_status fx_z63_pixel_shift_merge(struct FxZ63PortState *port,
                                     const nefx_job *job,
                                     const nefx_source *source,
                                     const nefx_sink *sink,
                                     const nefx_observer *observer);
void fx_z63_pixel_shift_set_runner(struct FxZ63PortState *port,
                                   FxZ63PixelShiftRunner runner, void *ctx);
int fx_z63_pixel_shift_run_selected(struct FxZ63PortState *port);
int fx_z63_pixel_shift_text(struct FxZ63PortState *port, int32_t language,
                            int32_t id, const uint16_t **text, uint32_t *bytes);

#endif
