/* theme/theme/theme_core.c (z6iii-theme-loader) built into the Port
 * unchanged except for its licence line; the Port brings memset and memcpy. See theme_builtin.c. */
#define THEME_HOST_HAS_LIBC 1
void *memset(void *d, int c, unsigned long n);
void *memcpy(void *d, const void *s, unsigned long n);
#include "theme/theme/theme_core.c"
