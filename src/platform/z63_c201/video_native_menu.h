/* C2.01 group 2. Keep the final 16 descriptor bytes that Nikon stores
 * beyond FxNativeDescriptor. Only unpublished, owned copies are edited. */
#ifndef FX_Z63_VIDEO_NATIVE_MENU_H
#define FX_Z63_VIDEO_NATIVE_MENU_H
#include "fenestra_native_menu.h"

enum { VIDEO_FILE = 0x116, VIDEO_TONE = 0x117, PR_STD = 11821, PR_SLOG = 11824,
       HV_SLOG = 11826, HV_LOG3 = 11828, PR_HQ = 0x31b9, HV10 = 0x31ba };
typedef struct {
    FxNativePage page;
    FxNativeDescriptor desc;
    uint64_t tail[2];
    FxNativeRow rows[13];
    uintptr_t events[13], callbacks[5];
    FxNativeEvent actions[16], stock[2][16];
} VideoList;

static inline uint32_t video_hash(const void *data, size_t n) {
    const uint8_t *bytes = data;
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *bytes++) * 16777619u;
    return h;
}

static inline int video_original(const FxNativePage *p, int tone) {
    if (!p || p->identity != (tone ? 0x1170002u : 0x1160002u) ||
        p->descriptor != (tone ? 0xa028cb220ull : 0xa028cb1d0ull) ||
        p->callbacks != (tone ? 0xa028f5978ull : 0xa028f5950ull)) return 0;
    const FxNativeDescriptor *d = (const FxNativeDescriptor *)p->descriptor;
    return video_hash(d, 80) == (tone ? 0xfc61a60cu : 0xbfed543fu) &&
        video_hash((void *)p->callbacks, 40) == (tone ? 0xfe976fa1u : 0xd9916e92u) &&
        video_hash((void *)d->header, tone ? 476u : 680u) == (tone ? 0x91e1f5a2u : 0x43b39163u) &&
        video_hash((void *)d->rows, tone ? 396u : 440u) == (tone ? 0x75e9b2afu : 0xb346fb8du) &&
        video_hash((void *)d->events, tone ? 72u : 80u) == (tone ? 0x2b6a8a40u : 0xd1ff0e0fu) &&
        video_hash((void *)(uintptr_t)(tone ? 0x43ceca78u : 0x43ceb678u),
                   tone ? 2560u : 5120u) == (tone ? 0x11325341u : 0x26ca2145u);
}

static inline void video_build(VideoList *v, const FxNativePage *p, uintptr_t entry,
                        uintptr_t pick, uint32_t text) {
    const FxNativeDescriptor *d = (const FxNativeDescriptor *)p->descriptor;
    const FxNativeRow *rows = (const FxNativeRow *)d->rows;
    const uintptr_t *events = (const uintptr_t *)d->events;
    const int tone = d->count == 9u;
    const unsigned donor = tone ? 5u : 3u;
    memcpy(v->callbacks, (void *)p->callbacks, sizeof(v->callbacks));
    v->callbacks[0] = entry;
    fx_native_page_initialize(&v->page, p, p->identity, (uintptr_t)&v->desc, v->callbacks, 0);
    v->desc = *d;
    memcpy(v->tail, d + 1, sizeof(v->tail));
    v->desc.rows = (uintptr_t)v->rows;
    v->desc.events = (uintptr_t)v->events;
    memcpy(v->actions, (void *)events[donor], sizeof(v->actions));
    for (unsigned i = 0; i < 16; i++) {
        FxNativeEvent *e = &v->actions[i];
        if (tone && e->callback == 0x40590fc0u) e->callback = pick;
        /* Nikon's direct-confirm fallback is H.265 8-bit for unknown IDs. */
        if (!tone && (e->event == 0x2b8u || e->event == 0x2dbu)) {
            e->callback = 0x403c2c5cu;
            e->next = VIDEO_TONE;
        }
    }
    for (unsigned i = 0; i < d->count; i++) {
        unsigned j = !tone && i > donor ? i + 3u : i;
        v->rows[j] = rows[i];
        v->events[j] = (tone ? i >= 4u : i == donor) ? (uintptr_t)v->actions : events[i];
    }
    const uint32_t ids[] = {PR_SLOG, PR_SLOG + 1u, HV_SLOG, HV_LOG3};
    for (unsigned i = 0; i < (tone ? 4u : 3u); i++) {
        unsigned j = tone ? 9u + i : 4u + i;
        v->rows[j] = rows[tone && i >= 2u ? 8u : donor];
        v->rows[j].word[0] = text + 1u + (tone ? i % 2u : i);
        v->rows[j].word[4] &= ~UINT32_C(0x221d);
        v->rows[j].word[6] = tone ? ids[i] : PR_STD + i;
        v->events[j] = (uintptr_t)v->actions;
    }
    v->desc.count = 13u;
}

/* All file rows can lead into an added grade. Keep their distinct confirm
 * behaviour while intercepting movement on both sides of the new rows. */
static inline void video_bind_moves(VideoList *v, int tone, uintptr_t move) {
    if (!tone) {
        memcpy(v->stock[0], (void *)v->events[0], sizeof(v->actions));
        memcpy(v->stock[1], (void *)v->events[9], sizeof(v->actions));
        for (unsigned i = 0; i < 13; ++i)
            if (v->events[i] != (uintptr_t)v->actions)
                v->events[i] = (uintptr_t)v->stock[i >= 9u];
    }
    for (unsigned j = 0; j < (tone ? 1u : 3u); ++j) {
        FxNativeEvent *ev = j ? v->stock[j - 1u] : v->actions;
        for (unsigned i = 0; i < 16; ++i) {
            if (ev[i].callback == (tone ? 0x40590d74u : 0x40590464u) ||
                ev[i].callback == (tone ? 0x40590f50u : 0x405904fcu)) ev[i].callback = move;
        }
    }
}

static inline unsigned video_help_id(uint32_t id, unsigned base) {
    if (id >= PR_STD && id < PR_STD + 3u) return base + id - PR_STD;
    if (id == PR_SLOG || id == HV_SLOG) return base + 3u;
    if (id == PR_SLOG + 1u || id == HV_LOG3) return base + 4u;
    return 0;
}

static inline int video_grade(uint32_t id) {
    if (id == PR_HQ) return 0;
    if (id >= PR_STD && id < PR_STD + 3u) return (int)(id - PR_STD + 1u);
    return -1;
}

/* The raw families retain their stock entry and event handlers. */
static inline int video_visible(uint32_t parent, unsigned row, int logs) {
    if (video_grade(parent) >= 0)
        return row == 4u || row == 5u || (logs && (row == 9u || row == 10u));
    return parent == HV10 && ((row >= 6u && row <= 8u) || (logs && (row == 11u || row == 12u)));
}

static inline int video_admit(uint32_t parent, unsigned row, int logs, int grades, int busy) {
    return !busy && video_visible(parent, row, logs) && (grades || video_grade(parent) <= 0);
}
#endif
