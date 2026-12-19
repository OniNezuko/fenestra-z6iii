#ifndef FENESTRA_Z63_THEME_BUILTIN_H
#define FENESTRA_Z63_THEME_BUILTIN_H

#include <stdint.h>

struct FxZ63PortState;

#define FX_Z63_THEME_FEATURE_ID "theme"
#define FX_Z63_THEME_MAX 16u                  /* themes listed from A:\FENESTRA\THEMES */
#define FX_Z63_THEME_NAME_CHARS 44u
#define FX_Z63_THEME_RELOAD UINT32_C(0xffffffff)
#define FX_Z63_THEME_RESTORE UINT32_C(0xfffffffe)   /* apply the saved choice again */
#define FX_Z63_THEME_ORIGINAL UINT32_C(0xfffffffd)  /* original look, choice kept */

enum {
    FX_Z63_THEME_OFF = 0u,        /* feature off, or theme.wlm on the card */
    FX_Z63_THEME_WAITING,         /* worker started, camera UI not up yet */
    FX_Z63_THEME_LISTING,
    FX_Z63_THEME_APPLYING,
    FX_Z63_THEME_APPLIED,
    FX_Z63_THEME_FAILED,
};

int fx_z63_theme_allowed(const struct FxZ63PortState *port);
/* Attach: starts the theme worker (unless theme.wlm is on the card). With
 * the feature off it only waits; nothing is read or patched. */
void fx_z63_theme_prepare(struct FxZ63PortState *port);
/* Feature on again: apply the saved choice. */
void fx_z63_theme_arm(struct FxZ63PortState *port);
/* Feature off: back to the original look, the saved choice is kept. */
void fx_z63_theme_rollback(struct FxZ63PortState *port);

/* For the menu (any task). The list is a snapshot the worker publishes;
 * the generation changes whenever the list, the current theme or the status
 * changes. */
uint32_t fx_z63_theme_generation(void);
uint32_t fx_z63_theme_count(void);
const char *fx_z63_theme_name(uint32_t index);       /* ASCII; "" past the count */
int32_t fx_z63_theme_current(void);                   /* index, count = original, -1 unknown */
uint32_t fx_z63_theme_state(void);
const char *fx_z63_theme_detail(void);                /* ASCII reason or warning, may be "" */
/* index < count: that theme; index == count: the original look (both saved);
 * FX_Z63_THEME_RELOAD: list the folder again; FX_Z63_THEME_RESTORE /
 * FX_Z63_THEME_ORIGINAL: see arm / rollback. Applied by the worker. */
void fx_z63_theme_request(uint32_t index);

#endif
