#ifndef FENESTRA_Z63_CLEANUP_BUILTIN_H
#define FENESTRA_Z63_CLEANUP_BUILTIN_H

#include <stdint.h>

struct FxZ63PortState;

#define FX_Z63_CLEANUP_FEATURE_ID "card_cleanup"

enum {
    FX_Z63_CLEANUP_IDLE = 0u,       /* nothing counted for the chosen cards */
    FX_Z63_CLEANUP_COUNTING,
    FX_Z63_CLEANUP_COUNTED,         /* a count is shown; delete needs two presses */
    FX_Z63_CLEANUP_ARMED,           /* first delete press seen, lapses after ~60 s */
    FX_Z63_CLEANUP_DELETING,
    FX_Z63_CLEANUP_DONE,
    FX_Z63_CLEANUP_UNSUPPORTED,     /* the firmware's file wrappers are not the stock code */
    FX_Z63_CLEANUP_NO_WORKER,
};

typedef struct {
    uint32_t present, files, dirs;
    uint64_t bytes;
} FxZ63CleanupCard;

int fx_z63_cleanup_allowed(const struct FxZ63PortState *port);
/* Attach: starts the worker task (it only waits until a menu press). */
void fx_z63_cleanup_prepare(struct FxZ63PortState *port);

/* For the menu (UI task). */
uint32_t fx_z63_cleanup_phase(void);
uint32_t fx_z63_cleanup_target(void);                 /* 0 both cards, 1 A: only, 2 B: only */
void fx_z63_cleanup_card(uint32_t k, FxZ63CleanupCard *out);   /* k 0 A:, 1 B: (last count) */
uint32_t fx_z63_cleanup_any(void);                    /* the last count found something to delete */
void fx_z63_cleanup_result(uint32_t *deleted, uint32_t *failed);
/* Menu presses; each waits up to wait_ms for the worker so short jobs show their result. */
void fx_z63_cleanup_next_target(void);
void fx_z63_cleanup_count(uint32_t wait_ms);
void fx_z63_cleanup_delete_press(uint32_t wait_ms);

#endif
