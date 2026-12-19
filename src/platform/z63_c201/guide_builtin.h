#ifndef FX_Z63_GUIDE_BUILTIN_H
#define FX_Z63_GUIDE_BUILTIN_H
/* Built-in handheld guide (手持引导). See guide_builtin.c. */
#include <stdint.h>

struct FxZ63PortState;

#define FX_Z63_GUIDE_FEATURE_ID "handheld_guide"

enum {
    FX_Z63_GUIDE_NOT_STARTED = 0u,  /* no worker yet (or no Port) */
    FX_Z63_GUIDE_WAITING,           /* worker up, waiting for the menu and the stabiliser */
    FX_Z63_GUIDE_READY,             /* checks passed; switches work */
    FX_Z63_GUIDE_UNUSABLE,          /* firmware differs, or still in memory from before */
    FX_Z63_GUIDE_MODULE,            /* PLUGINS\guide.wlm is on the card: the module runs it */
    FX_Z63_GUIDE_NO_WORKER,
};

int fx_z63_guide_allowed(const struct FxZ63PortState *port);
void fx_z63_guide_prepare(struct FxZ63PortState *port);
void fx_z63_guide_arm(struct FxZ63PortState *port);       /* gate switched it on */
void fx_z63_guide_rollback(struct FxZ63PortState *port);  /* gate switched it off: guide off */

uint32_t fx_z63_guide_phase(void);
int fx_z63_guide_on(void);                 /* 1 on, 0 off */
int fx_z63_guide_partly(void);             /* some hooks left: OK turns it off */
int fx_z63_guide_ps_on(void);              /* steady pixel shift */
int fx_z63_guide_busy(void);               /* a request is being carried out */
uint32_t fx_z63_guide_shots(void);         /* frames in the last burst */
/* The last message ("" when none), copied into out (ASCII, NUL-terminated). */
void fx_z63_guide_message(char *out, uint32_t bytes);
int32_t fx_z63_guide_saved(void);          /* last save: file number, negative error, 0 none */

/* Menu presses; each waits up to wait_ms for the worker to finish. */
void fx_z63_guide_press_toggle(uint32_t wait_ms);
void fx_z63_guide_press_ps(uint32_t wait_ms);
void fx_z63_guide_press_save(uint32_t wait_ms);
#endif
