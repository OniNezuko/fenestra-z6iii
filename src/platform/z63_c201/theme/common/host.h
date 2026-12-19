/* What a feature needs from whatever loads it. SPDX-License-Identifier: MPL-2.0.
 *
 * The feature code (theme/theme_core.c) calls only this, plus the firmware addresses it names itself.
 * One adapter per loader fills the struct: fenestra/main_fenestra.c does it for Fenestra. Porting to another
 * loader means writing another adapter and another main file; theme_core.c and the handlers in
 * theme/tcave.S and theme/tpal.S do not change.
 */
#ifndef Z63_HOST_H
#define Z63_HOST_H
#include <stdint.h>

#define HOST_READ      0
#define HOST_WRITE     1            /* create the file when missing, truncate it when not */
#define HOST_BACK      (-1)         /* menu: the user left the list without choosing */
#define HOST_NAME_MAX  64u          /* bytes per name in dir_names */
#define HOST_PATH_MAX  64u          /* longest relative path open() takes */

struct host {
    /* Files in the loader's own folder on its card. Paths are relative to that folder, '/' separated. */
    int (*open)(const char *path, int mode);                 /* handle >= 0, or negative */
    int (*read)(int fd, void *buf, uint32_t len);            /* bytes read, 0 at the end, negative on error.
                                                              * Ask for 256 bytes or less at a time: on the
                                                              * camera a read that covers whole 512-byte
                                                              * sectors can leave stale cache contents. */
    int (*write)(int fd, const void *buf, uint32_t len);     /* bytes written, or <= 0 */
    int (*seek)(int fd, int64_t offset);                     /* absolute; returns the new position */
    int (*close)(int fd);                                    /* 0 when the data is safely closed */
    /* Every file name of a folder: `cap` names of HOST_NAME_MAX bytes into `names`; the count, 0 or
     * negative when it cannot. May be a null pointer. */
    int32_t (*dir_names)(const char *dir, char *names, uint32_t cap);

    /* A list on the camera's menu page; blocks until a row is chosen (its index) or HOST_BACK. */
    int32_t (*menu)(const char *title, const char *const *rows, uint32_t count, uint32_t selected);
    void (*sleep_ms)(uint32_t ms);

    /* Write `len` bytes (a multiple of 4, at most 64, inside one 64-byte line) over firmware code or
     * the code cave, with the cache maintenance that needs. 0 on success. */
    int (*patch_code)(void *address, const void *bytes, uint32_t len);

    /* How this run started. */
    int autorun_listed;      /* 1: the loader is set to run this program at every power-on */
    int autorun;             /* 1: this run is that power-on run; 0: opened from the menu; -1: cannot tell */

    /* The loader's card, for programs that work on the whole card. */
    char card_root[4];       /* "B:\" ; empty when the adapter could not establish it */
    const char *folder;      /* the loader's folder at the card root, e.g. "FENESTRA" */
};
#endif
