/* Small helpers: clock, memory, cancellation, status texts, strings, CRC. */
#include "psm_int.h"

PsmG psm_g;

#if !defined(__aarch64__)
uint32_t pc_ms(void);              /* provided by the PC test harness */
#endif

uint64_t psm_ticks(void)
{
#if defined(__aarch64__)
    uint64_t c;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(c));
    return c;
#else
    return pc_ms();
#endif
}

static uint64_t tick_div(void)
{
#if defined(__aarch64__)
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    if (!f) return 0;
    f /= 1000u;
    return f ? f : 1u;
#else
    return 1u;
#endif
}

uint32_t psm_ticks_ms(uint64_t t)
{
    uint64_t d = tick_div();
    return d ? (uint32_t)(t / d) : 0u;
}

uint32_t psm_ms(void) { return psm_ticks_ms(psm_ticks()); }

/* 64-byte aligned blocks; the host pointer is kept just below the block. */
void *psm_alloc(uint32_t bytes)
{
    if (bytes > 0xFFFFFFFFu - 128u) return 0;
    uint8_t *raw = (uint8_t *)psm_host_alloc(bytes + 72u, 0u);
    if (!raw) return 0;
    uintptr_t a = ((uintptr_t)raw + 8u + 63u) & ~(uintptr_t)63u;
    ((void **)a)[-1] = raw;
    return (void *)a;
}

void psm_free(void *p)
{
    if (p) psm_host_release(((void **)p)[-1]);
}

int psm_cancelled(void)
{
    if (!psm_g.cancel && (fxh_stopping() || fxh_presses(0) != psm_g.press[0] || fxh_presses(1) != psm_g.press[1]))
        psm_g.cancel = 1;
    return psm_g.cancel;
}

void ui_text(const char *s) { fxh_row(2u, s); }

void ui_step(const char *s)
{
    uint32_t now = psm_ms();
    if (now - psm_g.last_text >= 500u) {
        fxh_row(2u, s);
        psm_g.last_text = now;
    } else {
        fxh_sleep(0u);
    }
}

uint16_t psm_crc16(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFu;
    while (n--) {
        c ^= (uint32_t)*p++ << 8;
        for (int i = 0; i < 8; ++i) c = (c & 0x8000u) ? ((c << 1) ^ 0x1021u) & 0xFFFFu : (c << 1) & 0xFFFFu;
    }
    return (uint16_t)c;
}

uint32_t slen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) ++n;
    return n;
}

char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

int ieqn(const char *a, const char *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (lc(a[i]) != lc(b[i])) return 0;
    return 1;
}

int ieq(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        if (lc(*a) != lc(*b)) return 0;
        if (!*a) return 1;
    }
}

void sb_init(Sb *b, char *mem, uint32_t cap)
{
    b->p = mem; b->len = 0; b->cap = cap;
    if (cap) mem[0] = 0;
}

void sb_c(Sb *b, char c)
{
    if (b->len + 1u < b->cap) { b->p[b->len++] = c; b->p[b->len] = 0; }
}

void sb_n(Sb *b, const char *s, uint32_t n)
{
    for (uint32_t i = 0; i < n && s[i]; ++i) sb_c(b, s[i]);
}

void sb_s(Sb *b, const char *s)
{
    while (*s) sb_c(b, *s++);
}

void sb_u(Sb *b, uint64_t v)
{
    char t[24];
    uint32_t n = 0;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v);
    while (n) sb_c(b, t[--n]);
}
