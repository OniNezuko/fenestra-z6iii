/* Folder listing for the Z6III C2.01 plugins. GPL-3.0-or-later. */
#ifndef FXDIR_H
#define FXDIR_H
#include <stdint.h>
#define FXD_NAME_MAX 64u
#define FXD_ALL 0u
#define FXD_FILES 1u
#define FXD_FOLDERS 2u
int fxd_supported(void);
/* Names (plain ASCII; others skipped) in `dir` ("A:\\FENESTRA\\SOUNDS"), at most `cap`; sizes may be 0.
   The count, or -1 when the firmware's enumerator is not the stock one. One caller at a time. */
int32_t fxd_list(const char *dir, uint32_t want, char (*names)[FXD_NAME_MAX], uint64_t *sizes, uint32_t cap);
#endif
