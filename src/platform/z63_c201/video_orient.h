#ifndef FENESTRA_Z63_VIDEO_ORIENT_H
#define FENESTRA_Z63_VIDEO_ORIENT_H

#include <stdint.h>

struct FxZ63PortState;

/* Portrait video: writes a QuickTime tkhd display matrix into every movie so
 * players show clips shot with the camera on its side upright. Built in from
 * the camera-tested vorient.wlm; the setting stays in A:\FENESTRA\VORIENT.CFG
 * (one digit), which the module used too. */
#define FX_Z63_VIDEO_ORIENT_FEATURE_ID "video_orient"

enum {
    FX_Z63_VO_OFF = 0u,      /* landscape, as stock */
    FX_Z63_VO_CW90,
    FX_Z63_VO_CCW90,
    FX_Z63_VO_180,
    FX_Z63_VO_COUNT,
};

enum {
    FX_Z63_VO_NOT_STARTED = 0u,
    FX_Z63_VO_INSTALLED,
    FX_Z63_VO_MODULE,        /* PLUGINS\vorient.wlm is on the card: it keeps the hook */
    FX_Z63_VO_REFUSED,       /* the firmware site or the page holds something else */
    FX_Z63_VO_UNHOOKED,      /* feature off: stock instruction back */
};

int fx_z63_video_orient_allowed(const struct FxZ63PortState *port);
/* Attach: read the saved mode, copy the handler and hook (unless the module
 * is on the card or the feature is off). */
void fx_z63_video_orient_prepare(struct FxZ63PortState *port);
void fx_z63_video_orient_arm(struct FxZ63PortState *port);
void fx_z63_video_orient_rollback(struct FxZ63PortState *port);
uint32_t fx_z63_video_orient_mode(void);
uint32_t fx_z63_video_orient_state(void);
/* Menu: takes effect for clips started from then on; saved. 1 on success. */
int fx_z63_video_orient_select(struct FxZ63PortState *port, uint32_t mode);

#endif
