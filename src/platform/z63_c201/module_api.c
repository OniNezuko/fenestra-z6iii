/* Port services for C2.01 native resident modules: owned code patches, menu
 * rows and the UI-ready signal. See include/fenestra_z63_module.h. */
#include "module_api.h"
#include "../../card_boot_native.h"
#include "fenestra.h"
#include <stdatomic.h>


#define TEXT_BEGIN UINT64_C(0x40200000)
#define TEXT_END   UINT64_C(0x41680000)   /* z63patch's cave starts here */
#define CAVE_BEGIN UINT64_C(0x416f6000)   /* after the Port's W2 caves 0x416f0000..0x416f5980 */
#define CAVE_END   UINT64_C(0x41800000)   /* the stock image is zero up to 0x41801000 */
#define DDR_BEGIN  UINT64_C(0xa00000000)
#define DDR_END    UINT64_C(0xa80000000)
#define PAGE_MASK  UINT64_C(0x0000fffffffff000)
#define WORD_SLOTS 128u
#define CAVE_SLOTS 64u
#define CAVE_RETIRED UINT32_MAX   /* claimed by a module that has stopped */

typedef struct { uint64_t address; uint32_t owner, original, value, reserved; } PatchWord;
typedef struct { uint64_t page; uint32_t owner, reserved; } CavePage;

static PatchWord words_table[WORD_SLOTS];
static CavePage caves[CAVE_SLOTS];
static _Atomic uint32_t patch_lock;
typedef struct { _Atomic uint32_t owner; uint32_t reserved; _Atomic uintptr_t rows; } RowsSlot;
static RowsSlot rows_slots[FX_Z63_MODULE_ROW_OWNERS];
static _Atomic uint32_t rows_generation;
static _Atomic uint32_t ui_ready;

static int lock_take(uint32_t tries) {
    for (uint32_t i = 0u; i < tries; ++i) {
        uint32_t idle = 0u;
        if (atomic_compare_exchange_strong_explicit(&patch_lock, &idle, 1u, memory_order_acquire,
                                                    memory_order_relaxed))
            return 1;
        (void)fx_card_boot_wait_ms(0, 1u);
    }
    return 0;
}
static void lock_drop(void) { atomic_store_explicit(&patch_lock, 0u, memory_order_release); }

/* Writable DDR identity view (VA == PA) of a mapped, DDR-backed address, or 0. */
static uintptr_t identity_view(uintptr_t va) {
    uint64_t r = fx_card_boot_translation(va, 0u);
    if (r & 1u) return 0u;
    uint64_t pa = (r & PAGE_MASK) | (va & 0xfffu);
    if (pa < DDR_BEGIN || pa >= DDR_END) return 0u;
    uint64_t w = fx_card_boot_translation((uintptr_t)pa, 1u);
    if ((w & 1u) || (w & PAGE_MASK) != (pa & PAGE_MASK)) return 0u;
    return (uintptr_t)pa;
}

static void sync_code(uintptr_t view, uint32_t bytes) {
    fx_card_boot_clean(view, bytes);
    fx_card_boot_sync_instructions();
}

static PatchWord *find_word(uint64_t address) {
    for (uint32_t i = 0u; i < WORD_SLOTS; ++i)
        if (words_table[i].owner && words_table[i].address == address) return &words_table[i];
    return 0;
}

int64_t fx_z63_code_patch(uint64_t owner, uint64_t address, const uint32_t *words, uint64_t count,
                          const uint32_t *expected, uint64_t flags) {
    if (!owner || owner >= UINT32_MAX || !words || !count || count > FX_Z63_PATCH_MAX_WORDS ||
        (address & 3u) || (flags & ~(uint64_t)FX_Z63_PATCH_KEEP))
        return FX_ARGUMENT;
    if (count * 4u > UINT64_MAX - address) return FX_BOUNDS;
    uint64_t end = address + count * 4u;
    if ((address & ~UINT64_C(63)) != ((end - 1u) & ~UINT64_C(63))) return FX_BOUNDS;
    const int keep = (flags & FX_Z63_PATCH_KEEP) != 0u;
    const int text = address >= TEXT_BEGIN && end <= TEXT_END;
    const int cave = address >= CAVE_BEGIN && end <= CAVE_END;
    if (keep ? !cave : !text) return FX_BOUNDS;
    if (text && fx_card_port_route_overlaps((uintptr_t)address, (uint32_t)(count * 4u))) return FX_CAPABILITY;
    if (!fx_z63_resident_owner_live((uint32_t)owner)) return FX_STATE;
    if (!lock_take(200u)) return FX_BUSY;
    /* Again under the lock: a release that ran meanwhile must win. */
    FxResult result = fx_z63_resident_owner_live((uint32_t)owner) ? FX_OK : FX_STATE;
    uintptr_t view = identity_view((uintptr_t)address);
    volatile uint32_t *live = (volatile uint32_t *)view;
    uint32_t current[FX_Z63_PATCH_MAX_WORDS];
    if (result == FX_OK && !view) result = FX_CAPABILITY;
    for (uint32_t i = 0u; result == FX_OK && i < count; ++i) {
        current[i] = live[i];
        if (expected && current[i] != expected[i]) result = FX_STALE;
    }
    if (result == FX_OK && keep) {
        uint64_t page = address & ~UINT64_C(0xfff);
        CavePage *mine = 0, *free_slot = 0;
        for (uint32_t i = 0u; i < CAVE_SLOTS; ++i) {
            if (!caves[i].owner) { if (!free_slot) free_slot = &caves[i]; continue; }
            if (caves[i].page != page) continue;
            if (caves[i].owner != (uint32_t)owner) result = FX_BUSY;
            else mine = &caves[i];
        }
        if (result == FX_OK && !mine) {
            if (!free_slot) result = FX_BUDGET;
            else *free_slot = (CavePage){page, (uint32_t)owner, 0u};
        }
    }
    if (result == FX_OK && !keep) {
        uint32_t needed = 0u, free_slots = 0u;
        for (uint32_t i = 0u; i < WORD_SLOTS; ++i) if (!words_table[i].owner) ++free_slots;
        for (uint32_t i = 0u; result == FX_OK && i < count; ++i) {
            PatchWord *w = find_word(address + 4u * i);
            if (w && w->owner != (uint32_t)owner) result = FX_BUSY;
            /* Someone else changed our word since: the recorded original
             * would no longer be right to write back. */
            else if (w && current[i] != w->value) result = FX_STALE;
            else if (!w && current[i] != words[i]) ++needed;
        }
        if (result == FX_OK && needed > free_slots) result = FX_BUDGET;
    }
    if (result == FX_OK) {
        for (uint32_t i = 0u; i < count; ++i) {
            if (!keep) {
                PatchWord *w = find_word(address + 4u * i);
                if (w) w->value = words[i];
                else if (current[i] != words[i]) {
                    for (uint32_t k = 0u; k < WORD_SLOTS; ++k) {
                        if (words_table[k].owner) continue;
                        words_table[k] = (PatchWord){address + 4u * i, (uint32_t)owner, current[i], words[i], 0u};
                        break;
                    }
                }
            }
            if (current[i] != words[i])
                atomic_store_explicit((_Atomic uint32_t *)(view + 4u * i), words[i], memory_order_relaxed);
        }
        sync_code(view, (uint32_t)(count * 4u));
    }
    lock_drop();
    return result;
}

/* Port built-in features: the same kept-cave pages and text words as module
 * patches, owned by FX_Z63_PORT_OWNER so no module can take them. Firmware
 * hooks whose callers may run outside the Port's own address space (audio
 * tasks) jump into such a page, as the camera-tested modules did. */
FxResult fx_z63_port_cave_write(uint64_t address, const void *data, uint32_t bytes) {
    if (!data || !bytes || bytes > 0x1000u || bytes > UINT64_MAX - address) return FX_ARGUMENT;
    uint64_t end = address + bytes;
    if (address < CAVE_BEGIN || end > CAVE_END ||
        (address & ~UINT64_C(0xfff)) != ((end - 1u) & ~UINT64_C(0xfff)))
        return FX_BOUNDS;
    if (!lock_take(200u)) return FX_BUSY;
    FxResult result = FX_OK;
    uint64_t page = address & ~UINT64_C(0xfff);
    CavePage *mine = 0, *free_slot = 0;
    for (uint32_t i = 0u; i < CAVE_SLOTS; ++i) {
        if (!caves[i].owner) { if (!free_slot) free_slot = &caves[i]; continue; }
        if (caves[i].page != page) continue;
        if (caves[i].owner != FX_Z63_PORT_OWNER) result = FX_BUSY;
        else mine = &caves[i];
    }
    if (result == FX_OK && !mine) {
        if (!free_slot) result = FX_BUDGET;
        else *free_slot = (CavePage){page, FX_Z63_PORT_OWNER, 0u};
    }
    uintptr_t view = result == FX_OK ? identity_view((uintptr_t)address) : 0u;
    if (result == FX_OK && !view) result = FX_CAPABILITY;
    if (result == FX_OK) {
        const uint8_t *src = (const uint8_t *)data;
        volatile uint8_t *dst = (volatile uint8_t *)view;
        for (uint32_t i = 0u; i < bytes; ++i) dst[i] = src[i];
        sync_code(view, bytes);
    }
    lock_drop();
    return result;
}

FxResult fx_z63_port_text_word(uint64_t address, uint32_t expect, uint32_t want) {
    if ((address & 3u) || address < TEXT_BEGIN || address + 4u > TEXT_END) return FX_BOUNDS;
    if (fx_card_port_route_overlaps((uintptr_t)address, 4u)) return FX_CAPABILITY;
    if (!lock_take(200u)) return FX_BUSY;
    FxResult result = FX_OK;
    uintptr_t view = identity_view((uintptr_t)address);
    PatchWord *w = find_word(address), *slot = 0;
    if (!view) result = FX_CAPABILITY;
    else if (w && w->owner != FX_Z63_PORT_OWNER) result = FX_BUSY;
    uint32_t current = view ? *(volatile uint32_t *)view : 0u;
    if (result == FX_OK && current != (w ? w->value : expect) && current != want) result = FX_STALE;
    if (result == FX_OK && !w) {
        for (uint32_t k = 0u; k < WORD_SLOTS && !slot; ++k)
            if (!words_table[k].owner) slot = &words_table[k];
        if (!slot) result = FX_BUDGET;
        else *slot = (PatchWord){address, FX_Z63_PORT_OWNER, expect, want, 0u};
    } else if (result == FX_OK) {
        w->value = want;
    }
    if (result == FX_OK && current != want) {
        atomic_store_explicit((_Atomic uint32_t *)view, want, memory_order_relaxed);
        sync_code(view, 4u);
    }
    lock_drop();
    return result;
}

void fx_z63_port_text_restore(uint64_t address) {
    if (!lock_take(200u)) return;
    PatchWord *w = find_word(address);
    if (w && w->owner == FX_Z63_PORT_OWNER) {
        uintptr_t view = identity_view((uintptr_t)address);
        if (view && atomic_load_explicit((_Atomic uint32_t *)view, memory_order_relaxed) == w->value) {
            atomic_store_explicit((_Atomic uint32_t *)view, w->original, memory_order_relaxed);
            sync_code(view, 4u);
        }
        if (view) *w = (PatchWord){0};
    }
    lock_drop();
}

FxResult fx_z63_port_patch(uint64_t address, const uint32_t *words, uint32_t count) {
    if (!words || !count || count > 16u || (address & 3u) || count * 4u > UINT64_MAX - address)
        return FX_ARGUMENT;
    uint64_t end = address + count * 4u;
    if ((address & ~UINT64_C(63)) != ((end - 1u) & ~UINT64_C(63))) return FX_BOUNDS;
    if (address >= CAVE_BEGIN && end <= CAVE_END)
        return fx_z63_port_cave_write(address, words, count * 4u);
    if (address < TEXT_BEGIN || end > TEXT_END) return FX_BOUNDS;
    if (fx_card_port_route_overlaps((uintptr_t)address, count * 4u)) return FX_CAPABILITY;
    if (!lock_take(200u)) return FX_BUSY;
    FxResult result = FX_OK;
    uintptr_t view = identity_view((uintptr_t)address);
    if (!view) result = FX_CAPABILITY;
    uint32_t needed = 0u, free_slots = 0u;
    for (uint32_t k = 0u; result == FX_OK && k < WORD_SLOTS; ++k) if (!words_table[k].owner) ++free_slots;
    for (uint32_t i = 0u; result == FX_OK && i < count; ++i) {
        PatchWord *w = find_word(address + 4u * i);
        uint32_t current = ((volatile uint32_t *)view)[i];
        if (w && w->owner != FX_Z63_PORT_OWNER) result = FX_BUSY;
        else if (w && current != w->value) result = FX_STALE;     /* someone else wrote it since */
        else if (!w && current != words[i]) ++needed;
    }
    if (result == FX_OK && needed > free_slots) result = FX_BUDGET;
    for (uint32_t i = 0u; result == FX_OK && i < count; ++i) {
        uint64_t at = address + 4u * i;
        PatchWord *w = find_word(at);
        uint32_t current = ((volatile uint32_t *)view)[i];
        if (w && words[i] == w->original) *w = (PatchWord){0};
        else if (w) w->value = words[i];
        else if (current != words[i]) {
            for (uint32_t k = 0u; k < WORD_SLOTS; ++k) {
                if (words_table[k].owner) continue;
                words_table[k] = (PatchWord){at, FX_Z63_PORT_OWNER, current, words[i], 0u};
                break;
            }
        }
        if (current != words[i])
            atomic_store_explicit((_Atomic uint32_t *)(view + 4u * i), words[i], memory_order_relaxed);
    }
    if (result == FX_OK) sync_code(view, count * 4u);
    lock_drop();
    return result;
}

/* Returns 1 when the owner holds nothing any more. */
static int release_locked(uint32_t owner) {
    int clean = 1, touched = 0;
    for (uint32_t i = WORD_SLOTS; i-- > 0u;) {
        PatchWord *w = &words_table[i];
        if (w->owner != owner) continue;
        uintptr_t view = identity_view((uintptr_t)w->address);
        if (!view) { clean = 0; continue; }
        _Atomic uint32_t *live = (_Atomic uint32_t *)view;
        /* Only undo our own value; leave a word someone else changed since. */
        if (atomic_load_explicit(live, memory_order_relaxed) == w->value) {
            atomic_store_explicit(live, w->original, memory_order_relaxed);
            sync_code(view, 4u);
            touched = 1;
        }
        *w = (PatchWord){0};
    }
    /* Cave pages stay claimed (by no live owner) until reboot: a firmware
     * task may still be running there, so no other module may reuse them. */
    for (uint32_t i = 0u; i < CAVE_SLOTS; ++i)
        if (caves[i].owner == owner) caves[i].owner = CAVE_RETIRED;
    (void)touched;
    return clean;
}

void fx_z63_module_release(uint32_t owner) {
    if (!owner) return;
    for (uint32_t i = 0u; i < FX_Z63_MODULE_ROW_OWNERS; ++i) {
        if (atomic_load_explicit(&rows_slots[i].owner, memory_order_acquire) != owner) continue;
        atomic_store_explicit(&rows_slots[i].rows, 0u, memory_order_release);
        atomic_store_explicit(&rows_slots[i].owner, 0u, memory_order_release);
        atomic_fetch_add_explicit(&rows_generation, 1u, memory_order_acq_rel);
    }
    int held = 0;
    for (uint32_t i = 0u; i < WORD_SLOTS && !held; ++i) held = words_table[i].owner == owner;
    for (uint32_t i = 0u; i < CAVE_SLOTS && !held; ++i) held = caves[i].owner == owner;
    if (!held || !lock_take(200u)) return;
    (void)release_locked(owner);
    lock_drop();
}

int64_t fx_z63_code_release(uint64_t owner) {
    if (!owner || owner > UINT32_MAX) return FX_ARGUMENT;
    if (!lock_take(200u)) return FX_BUSY;
    int clean = release_locked((uint32_t)owner);
    lock_drop();
    return clean ? FX_OK : FX_IO;
}

int64_t fx_z63_module_rows(uint64_t owner, FxZ63ModuleRows *rows) {
    if (!owner || owner >= UINT32_MAX || !rows || (rows->abi != 1u && rows->abi != FX_Z63_MODULE_ROWS_ABI) || !rows->count ||
        rows->count > FX_Z63_MODULE_ROWS_MAX || ((uintptr_t)rows & 7u))
        return FX_ARGUMENT;
    if (!fx_z63_resident_owner_live((uint32_t)owner)) return FX_STATE;
    RowsSlot *slot = 0;
    for (uint32_t i = 0u; i < FX_Z63_MODULE_ROW_OWNERS && !slot; ++i)
        if (atomic_load_explicit(&rows_slots[i].owner, memory_order_acquire) == (uint32_t)owner) slot = &rows_slots[i];
    for (uint32_t i = 0u; i < FX_Z63_MODULE_ROW_OWNERS && !slot; ++i) {
        uint32_t none = 0u;
        if (atomic_compare_exchange_strong_explicit(&rows_slots[i].owner, &none, (uint32_t)owner,
                                                    memory_order_acq_rel, memory_order_acquire))
            slot = &rows_slots[i];
    }
    if (!slot) return FX_BUDGET;
    atomic_store_explicit(&slot->rows, (uintptr_t)rows, memory_order_release);
    atomic_fetch_add_explicit(&rows_generation, 1u, memory_order_acq_rel);
    return FX_OK;
}

/* The registration holding global row `row` (slots in order, each with up to
 * four rows, at most FX_Z63_MODULE_ROWS_TOTAL in all), and the row inside it. */
static FxZ63ModuleRows *locate(uint32_t row, uint32_t *local, uint32_t *total) {
    uint32_t at = 0u;
    FxZ63ModuleRows *hit = 0;
    for (uint32_t i = 0u; i < FX_Z63_MODULE_ROW_OWNERS; ++i) {
        FxZ63ModuleRows *rows = (FxZ63ModuleRows *)atomic_load_explicit(&rows_slots[i].rows, memory_order_acquire);
        if (!rows || !fx_z63_resident_owner_live(atomic_load_explicit(&rows_slots[i].owner, memory_order_acquire)))
            continue;
        uint32_t n = rows->count;
        if (n > FX_Z63_MODULE_ROWS_MAX) n = FX_Z63_MODULE_ROWS_MAX;
        if (n > FX_Z63_MODULE_ROWS_TOTAL - at) n = FX_Z63_MODULE_ROWS_TOTAL - at;
        if (!hit && row >= at && row < at + n) { hit = rows; if (local) *local = row - at; }
        at += n;
    }
    if (total) *total = at;
    return hit;
}

/* Sort key of a registration: its title's first characters (an abi 1
 * registration has none and sorts last), so the list keeps one order
 * whatever order the modules happened to start in. */
static uint64_t title_key(const FxZ63ModuleRows *rows) {
    uint64_t key = 0u;
    for (uint32_t n = 0u; n < 4u; ++n) {
        uint16_t c = rows->abi >= 2u ? ((volatile const uint16_t *)rows->title)[n] : 0xffffu;
        key = key << 16 | c;
        if (!c) { key <<= 16u * (3u - n); break; }
    }
    return key;
}

/* The modules that show rows, sorted by title: for module k its first global
 * row and how many rows it has. Returns how many modules. */
uint32_t fx_z63_module_owners(uint32_t first[FX_Z63_MODULE_ROW_OWNERS], uint32_t count[FX_Z63_MODULE_ROW_OWNERS]) {
    uint32_t at = 0u, k = 0u;
    uint64_t key[FX_Z63_MODULE_ROW_OWNERS];
    for (uint32_t i = 0u; i < FX_Z63_MODULE_ROW_OWNERS; ++i) {
        FxZ63ModuleRows *rows = (FxZ63ModuleRows *)atomic_load_explicit(&rows_slots[i].rows, memory_order_acquire);
        if (!rows || !fx_z63_resident_owner_live(atomic_load_explicit(&rows_slots[i].owner, memory_order_acquire)))
            continue;
        uint32_t n = rows->count;
        if (n > FX_Z63_MODULE_ROWS_MAX) n = FX_Z63_MODULE_ROWS_MAX;
        if (n > FX_Z63_MODULE_ROWS_TOTAL - at) n = FX_Z63_MODULE_ROWS_TOTAL - at;
        if (!n) break;
        /* insertion by key; equal keys keep slot order */
        uint64_t mine = title_key(rows);
        uint32_t j = k;
        while (j && key[j - 1u] > mine) { key[j] = key[j - 1u]; first[j] = first[j - 1u]; count[j] = count[j - 1u]; --j; }
        key[j] = mine; first[j] = at; count[j] = n; ++k;
        at += n;
    }
    return k;
}

/* Title of module k (as fx_z63_module_owners counts): an abi 2 title, else
 * "模块 <k + 1>". 0 when there is no module k. */
int fx_z63_module_title(uint32_t k, uint16_t *out, uint32_t chars) {
    if (!out || chars < 8u) return 0;
    out[0] = 0u;
    uint32_t first[FX_Z63_MODULE_ROW_OWNERS], count[FX_Z63_MODULE_ROW_OWNERS];
    if (k >= fx_z63_module_owners(first, count)) return 0;
    uint32_t local = 0u;
    FxZ63ModuleRows *rows = locate(first[k], &local, 0);
    if (!rows) return 0;
    uint32_t n = 0u;
    if (rows->abi >= 2u) {
        uint32_t limit = chars - 1u < FX_Z63_MODULE_TITLE_CHARS - 1u ? chars - 1u : FX_Z63_MODULE_TITLE_CHARS - 1u;
        for (; n < limit; ++n) {
            uint16_t c = ((volatile const uint16_t *)rows->title)[n];
            if (!c) break;
            out[n] = c;
        }
    }
    if (!n) {
        out[n++] = 0x6a21u;  /* 模 */
        out[n++] = 0x5757u;  /* 块 */
        out[n++] = u' ';
        out[n++] = (uint16_t)(u'1' + k);
    }
    out[n] = 0u;
    return 1;
}

uint32_t fx_z63_module_rows_count(void) {
    uint32_t total = 0u;
    (void)locate(UINT32_MAX, 0, &total);
    return total;
}

uint32_t fx_z63_module_rows_generation(void) {
    return atomic_load_explicit(&rows_generation, memory_order_acquire);
}

int fx_z63_module_row_text(uint32_t row, uint16_t *out, uint32_t chars) {
    if (!out || chars < 2u) return 0;
    out[0] = 0u;
    uint32_t local = 0u;
    FxZ63ModuleRows *rows = locate(row, &local, 0);
    if (!rows) return 0;
    uint32_t limit = chars - 1u < FX_Z63_MODULE_ROW_CHARS - 1u ? chars - 1u : FX_Z63_MODULE_ROW_CHARS - 1u;
    for (uint32_t attempt = 0u; attempt < 8u; ++attempt) {
        uint32_t before = atomic_load_explicit(&rows->seq, memory_order_acquire);
        if (before & 1u) continue;
        uint32_t n = 0u;
        for (; n < limit; ++n) {
            uint16_t c = ((volatile const uint16_t *)rows->text[local])[n];
            if (!c) break;
            out[n] = c;
        }
        out[n] = 0u;
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&rows->seq, memory_order_relaxed) == before) return 1;
    }
    out[0] = 0u;
    return 0;
}

/* Count the press, then give the module's task (it polls about every 100 ms)
 * up to ~400 ms to rewrite its text: the firmware redraws the row as soon as
 * this action returns, and without the wait it showed the old text until the
 * page was opened again. The registration is looked up again on every step,
 * so a module that stops meanwhile is never read after its rows are gone. */
void fx_z63_module_row_press(uint32_t row) {
    uint32_t local = 0u;
    FxZ63ModuleRows *rows = locate(row, &local, 0);
    if (!rows) return;
    uint32_t before = atomic_load_explicit(&rows->seq, memory_order_acquire);
    atomic_fetch_add_explicit(&rows->presses[local], 1u, memory_order_acq_rel);
    for (uint32_t step = 0u; step < 40u; ++step) {
        if (fx_card_boot_wait_ms(0, 10u) != FX_OK) return;
        uint32_t again = 0u;
        if (locate(row, &again, 0) != rows || again != local) return;
        uint32_t now = atomic_load_explicit(&rows->seq, memory_order_acquire);
        if (now != before && !(now & 1u)) return;
    }
}

uint64_t fx_z63_ui_ready(void) { return atomic_load_explicit(&ui_ready, memory_order_acquire); }
void fx_z63_ui_set_ready(void) { atomic_store_explicit(&ui_ready, 1u, memory_order_release); }
