/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What the pixel-shift merge core (psmerge_core.c, from psmerge.wlm's main.c) needs from its host.
 * In psmerge.wlm these came from common/fxhost.c; in the Port, psmerge_builtin.c provides them over
 * the same card functions the module used. Paths without a drive are below A:\FENESTRA. */
#ifndef PSM_HOST_H
#define PSM_HOST_H
#include <stdint.h>
#define HOST_READ 0
#define HOST_WRITE 1
int fxh_open(const char *path, int mode);
int fxh_read(int fd, void *buf, uint32_t len);
int fxh_write(int fd, const void *buf, uint32_t len);
int64_t fxh_seek(int fd, int64_t offset);
int64_t fxh_size(int fd);
int fxh_close(int fd);
int fxh_remove(const char *path);
int fxh_save(const char *path, const void *buf, uint32_t len);
char *fxh_put(char *o, const char *s);
char *fxh_num(char *o, uint64_t v);
void fxh_sleep(uint32_t ms);
int fxh_stopping(void);
void fxh_row(uint32_t row, const char *utf8);    /* row 2: the status line */
uint32_t fxh_presses(uint32_t row);              /* rows 0 and 1: presses so far */
void *psm_host_alloc(uint32_t bytes, uint32_t pool);
void psm_host_release(void *p);

/* The core's entry points (psmerge_core.c, built with FP/SIMD on; call only on the merge task). */
int psm_core_init(void);                         /* 1 when ready */
int psm_core_supported(void);
int psm_core_run(uint32_t mode);                 /* PSM_MODE_NEWEST 0, PSM_MODE_ALL 1; engine status */
/* The group whose frames are exactly these paths ("A:\DCIM\..."), merged alone. */
int psm_core_run_frames(const char *const *paths, uint32_t count);
#endif
