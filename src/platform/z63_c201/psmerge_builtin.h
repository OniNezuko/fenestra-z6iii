/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Built-in tripod pixel-shift merge (psmerge.wlm's engine) behind the Port's Retouch > pixel shift
 * merge page: two rows start a job (newest group / every unmerged group) and the Port's own
 * "merge selected" row gets it as its RAW backend. */
#ifndef FENESTRA_Z63_PSMERGE_BUILTIN_H
#define FENESTRA_Z63_PSMERGE_BUILTIN_H
#include <stdint.h>

struct FxZ63PortState;

#define FX_Z63_PSMERGE_MODULE_PATH "A:\\FENESTRA\\PLUGINS\\psmerge.wlm"

void fx_z63_psmerge_prepare(struct FxZ63PortState *port);
/* 1 when the merge task runs (no psmerge.wlm on the card). */
int fx_z63_psmerge_available(void);
int fx_z63_psmerge_running(void);
/* Row 0: newest group, row 1: every unmerged group. While a job runs, either cancels it.
 * Waits up to wait_ms for the status line to change, so the page shows it. */
void fx_z63_psmerge_press(uint32_t row, uint32_t wait_ms);
/* The last status line as UTF-16 (0 before the first job). */
uint32_t fx_z63_psmerge_status(uint16_t *out, uint32_t cap);
#endif
