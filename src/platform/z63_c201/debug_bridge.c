/* C2.01 controlled debug bridge. Flash/NVM/firmware writes stay outside this interface. */
#include "debug_bridge.h"
#include "port.h"
#include "ptp.h"
#include "module_worker.h"
#include "storage_paths.h"
#include "fenestra_gate.h"
#include "../../card_boot_native.h"
#include "card_boot_profile.h"
#include "fenestra_memory.h"
#include "fenestra_ptp.h"
#include "fenestra_services.h"
#include "fenestra_sha256.h"
#if defined(__aarch64__)
#include "z63_debug_profile.h"
#endif

extern int fx_card_port_card_mounted(void);
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern uint32_t fx_z63_journal_native_remove(const char *);
extern uint64_t fx_z63_menu_navigate(uint32_t page);
/* Unconfirmed C2.01 ABIs stay fail-closed behind weak/preimage-gated hooks. */
extern int fx_z63_card_native_rename(const char *src, const char *dst) __attribute__((weak));
extern int fx_z63_ui_tap_preimage_ok(void) __attribute__((weak));
extern int fx_z63_ui_tap_inject(uint32_t norm_x, uint32_t norm_y, uint32_t action) __attribute__((weak));

#define DEBUG_DIAG_PATH FX_Z63_CONFIG_DIR "\\DIAG.TXT"
#define DEBUG_FLAG_PATH FX_Z63_CONFIG_DIR "\\B_" FX_BOOT_FIRMWARE_TAG ".FLG"
#define DEBUG_FLAG_BAK_PATH FX_Z63_CONFIG_DIR "\\B_" FX_BOOT_FIRMWARE_TAG ".BAK"
#define DEBUG_CARD_PREFIX FX_Z63_CONFIG_DIR "\\"
#define DEBUG_FS_OPEN_WRITE 0x101u

static int32_t debug_fs_write_fd = -1;
static char debug_fs_active_tmp[FX_Z63_DEBUG_FS_MAX_NAME + 24u];
static uint32_t debug_last_page_id = 690u;

enum { FX_Z63_LOG_INFO = 1u, FX_Z63_LOG_WARNING = 2u, FX_Z63_LOG_ERROR = 3u };
extern int fx_card_port_boot_aborted(void);

static uint32_t now_ms(void) {
    return (uint32_t)fx_card_boot_clock_ms(0);
}

static void lock(FxZ63PortState *state) {
    while (atomic_exchange_explicit(&state->debug_lock, 1u, memory_order_acquire)) {
        while (atomic_load_explicit(&state->debug_lock, memory_order_relaxed)) {}
    }
}

static void unlock(FxZ63PortState *state) {
    atomic_store_explicit(&state->debug_lock, 0u, memory_order_release);
}

static int binding_match(const FxZ63PortState *state, FxPlatformOwner *owner, uint64_t token) {
    return token && owner && state->debug_token == token &&
           state->debug_owner == (uintptr_t)owner;
}

static int master_allowed(const FxZ63PortState *state) {
    if (!state) return 0;
    if (!atomic_load_explicit(&state->fenestra_gate_enforced, memory_order_acquire))
        return 1;
    if (atomic_load_explicit(&state->fenestra_master_on, memory_order_acquire) == 0u)
        return 0;
    return state->fenestra_allowed_fn &&
        state->fenestra_allowed_fn(&state->fenestra_adapter, "debug_bridge");
}

static int debug_runtime_words_ok(void) {
#if defined(__aarch64__)
#define CHECK_WORD(address, word) \
    if (*(const volatile uint32_t *)(uintptr_t)(address) != (uint32_t)(word)) return 0
    FX_Z63_DEBUG_RUNTIME_CHECKS(CHECK_WORD);
#undef CHECK_WORD
#endif
    return 1;
}

static void resume_workers(FxZ63PortState *state) {
    if (!state || !state->workers) return;
    const uint32_t count = atomic_load_explicit(&state->worker_count, memory_order_acquire);
    for (uint32_t i = 0u; i < count; ++i)
        (void)fx_z63_worker_set_runtime_enabled(state->workers[i], 1u);
}

static void disable_locked(FxZ63PortState *state, const char *reason) {
    fx_ptp_enable(&state->ptp, 0);
    state->debug.enabled = 0u;
    state->debug.trigger_pending = 0u;
    state->debug.trigger_action = 0u;
    resume_workers(state);
    fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(), reason);
}

static FxResult copy_status(FxZ63PortState *state, FxServiceReply *reply) {
    if (!reply) return FX_ARGUMENT;
    FxZ63DebugBindingStatus status;
    fx_z63_debug_binding_status(&state->debug, &status);
    memcpy(reply->data, &status, sizeof(status));
    reply->bytes = (uint32_t)sizeof(status);
    return FX_OK;
}

void fx_z63_debug_prepare(FxZ63PortState *state) {
    if (!state) return;
    fx_z63_debug_init(&state->debug);
    atomic_store_explicit(&state->debug_lock, 0u, memory_order_relaxed);
    state->debug_owner = 0u;
    state->debug_token = 0u;
    fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                     "bridge initialized; disabled; Flash/NVM writes prohibited");
}

void fx_z63_debug_set_preimage(FxZ63PortState *state, int ready) {
    if (!state) return;
    lock(state);
    state->debug.preimage_ok = ready && debug_runtime_words_ok() ? 1u : 0u;
    if (!state->debug.preimage_ok)
        fx_z63_debug_log(&state->debug, FX_Z63_LOG_ERROR, now_ms(),
                         "stock preimage mismatch; bridge disabled");
    unlock(state);
}

void fx_z63_debug_session_changed(FxZ63PortState *state) {
    if (!state) return;
    lock(state);
    state->debug.trigger_pending = 0u;
    state->debug.trigger_action = 0u;
    resume_workers(state);
    fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                     "PTP session changed; pending job dropped");
    unlock(state);
}

void fx_z63_debug_revoke(FxZ63PortState *state) {
    if (!state) return;
    lock(state);
    disable_locked(state, "Fenestra master switch OFF; debug bridge disabled");
    unlock(state);
}

void fx_z63_debug_shutdown(FxZ63PortState *state) {
    if (!state) return;
    lock(state);
    fx_ptp_enable(&state->ptp, 0);
    state->debug.enabled = 0u;
    state->debug.attached = 0u;
    state->debug.trigger_pending = 0u;
    state->debug.trigger_action = 0u;
    state->debug_owner = 0u;
    state->debug_token = 0u;
    resume_workers(state);
    fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                     "shutdown revoked debug bridge and resumed workers");
    unlock(state);
}

static uint32_t probe_time(void *context) {
    (void)context;
    return now_ms();
}

static uint32_t probe_registers(void *context, uint64_t values[10]) {
    (void)context;
#if defined(__aarch64__)
    __asm__ volatile(
        "mrs %0,CurrentEL; mrs %1,daif; mrs %2,ttbr0_el1; mrs %3,ttbr1_el1;"
        "mrs %4,tcr_el1; mrs %5,mair_el1; mrs %6,vbar_el1; mrs %7,tpidrro_el0;"
        "mrs %8,cntpct_el0; mrs %9,cntfrq_el0"
        : "=r"(values[0]), "=r"(values[1]), "=r"(values[2]), "=r"(values[3]),
          "=r"(values[4]), "=r"(values[5]), "=r"(values[6]), "=r"(values[7]),
          "=r"(values[8]), "=r"(values[9])
        :
        : "memory");
    return FX_Z63_DEBUG_OK;
#else
    memset(values, 0, sizeof(uint64_t) * 10u);
    return FX_Z63_DEBUG_NOT_READY;
#endif
}

static uint32_t probe_read_memory(void *context, uint64_t address, uint8_t *output,
                                  uint32_t bytes) {
    (void)context;
    if (!output || !bytes || address < FX_Z63_DEBUG_RAM_BEGIN ||
        address >= FX_Z63_DEBUG_RAM_END || bytes > FX_Z63_DEBUG_RAM_END - address)
        return FX_Z63_DEBUG_DENIED;
    const uint64_t last = address + (uint64_t)(bytes - 1u);
    for (uint64_t page = address & ~UINT64_C(4095);; page += UINT64_C(4096)) {
        if (fx_card_boot_translation((uintptr_t)page, 0u) & 1u)
            return FX_Z63_DEBUG_DENIED;
        if (page >= (last & ~UINT64_C(4095))) break;
    }
    const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)address;
    for (uint32_t i = 0u; i < bytes; ++i) output[i] = source[i];
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_module_count(void *context) {
    const FxZ63PortState *state = context;
    return state ? atomic_load_explicit(&state->worker_count, memory_order_acquire) : 0u;
}

static uint32_t probe_module_get(void *context, uint32_t index, FxZ63DebugModule *output) {
    const FxZ63PortState *state = context;
    if (!state || !output) return FX_Z63_DEBUG_ARGUMENT;
    const uint32_t count = atomic_load_explicit(&state->worker_count, memory_order_acquire);
    if (index >= count || !state->workers) return FX_Z63_DEBUG_BOUNDS;
    if (!fx_z63_worker_snapshot(state->workers[index], output))
        return FX_Z63_DEBUG_NOT_READY;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_menu(void *context, FxZ63DebugMenu *output) {
    (void)context;
    return output && fx_z63_menu_snapshot(output) ? FX_Z63_DEBUG_OK
                                                  : FX_Z63_DEBUG_NOT_READY;
}

static uint32_t key_mask(uint32_t code) {
    switch (code) {
    case FX_Z63_DEBUG_KEY_UP: return UINT32_C(1) << 5;
    case FX_Z63_DEBUG_KEY_DOWN: return UINT32_C(1) << 4;
    case FX_Z63_DEBUG_KEY_LEFT: return UINT32_C(1) << 6;
    case FX_Z63_DEBUG_KEY_RIGHT: return UINT32_C(1) << 7;
    case FX_Z63_DEBUG_KEY_OK: return UINT32_C(1) << 16;
    case FX_Z63_DEBUG_KEY_MENU: return UINT32_C(1) << 31;
    case FX_Z63_DEBUG_KEY_BACK: return UINT32_C(1) << 30;
    default: return 0u;
    }
}

static uint32_t probe_remote_key(void *context, uint32_t code, uint32_t *mask) {
    FxZ63PortState *state = context;
    const uint32_t selected = key_mask(code);
    if (!state || !mask || !selected) return FX_Z63_DEBUG_ARGUMENT;
    if (!state->debug.preimage_ok || !debug_runtime_words_ok())
        return FX_Z63_DEBUG_INTEGRITY;
    *mask = selected;
#if defined(__aarch64__)
    typedef uintptr_t (*group_fn)(void);
    typedef void (*set_fn)(uintptr_t, uint32_t);
    const uintptr_t group = ((group_fn)(uintptr_t)FX_Z63_DEBUG_EVENT_GROUP_FN)();
    if (group < FX_Z63_DEBUG_RAM_BEGIN || group >= FX_Z63_DEBUG_RAM_END)
        return FX_Z63_DEBUG_INTEGRITY;
    ((set_fn)(uintptr_t)FX_Z63_DEBUG_EVENT_SET_FN)(group, selected);
#else
    extern int fx_z63_test_debug_key(uint32_t mask) __attribute__((weak));
    if (!fx_z63_test_debug_key || !fx_z63_test_debug_key(selected))
        return FX_Z63_DEBUG_NOT_READY;
#endif
    return FX_Z63_DEBUG_OK;
}

static int module_allowed(const char *name) {
    static const char *const allowed[] = {
        "ai_model_switch", "battery_guard", "cfgmenu", "compose", "debug_bridge",
        "false_color", "gyro_gcsv", "h265_quality", "nraw_tier", "paired_hdr",
        "photo_presets", "prores_ctrl", "r3d_ne", "raw_quality", "video_color_lut",
    };
    if (!name || !*name) return 0;
    for (uint32_t i = 0u; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        uint32_t j = 0u;
        while (allowed[i][j] && name[j] == allowed[i][j]) ++j;
        if (allowed[i][j]) continue;
        if (!name[j] || (name[j] == '.' && name[j + 1u] == 'w' &&
                         name[j + 2u] == 'l' && name[j + 3u] == 'm' &&
                         !name[j + 4u]))
            return 1;
    }
    return 0;
}

static FxZ63ModuleWorker *worker_at(FxZ63PortState *state, uint32_t index) {
    if (!state || !state->workers) return 0;
    const uint32_t count = atomic_load_explicit(&state->worker_count, memory_order_acquire);
    return index < count ? state->workers[index] : 0;
}

static uint32_t probe_remote_toggle(void *context, uint32_t index, uint32_t enabled,
                                    FxZ63DebugToggle *output) {
    FxZ63PortState *state = context;
    FxZ63ModuleWorker *worker = worker_at(state, index);
    if (!output || !worker) return FX_Z63_DEBUG_BOUNDS;
    FxZ63DebugModule module;
    if (!fx_z63_worker_snapshot(worker, &module)) return FX_Z63_DEBUG_NOT_READY;
    if (!module_allowed(module.name)) return FX_Z63_DEBUG_DENIED;
    if (fx_z63_worker_phase(worker) != 1u) return FX_Z63_DEBUG_NOT_READY;
    if (!fx_z63_worker_set_runtime_enabled(worker, enabled))
        return FX_Z63_DEBUG_NOT_READY;
    (void)fx_z63_worker_snapshot(worker, &module);
    memset(output, 0, sizeof(*output));
    output->index = index;
    output->enabled = fx_z63_worker_runtime_enabled(worker);
    output->applied = output->enabled == enabled ? 1u : 0u;
    output->phase = module.phase;
    output->entered = module.entered;
    return output->applied ? FX_Z63_DEBUG_OK : FX_Z63_DEBUG_NOT_READY;
}

static uint32_t probe_remote_test(void *context, uint32_t index,
                                  FxZ63DebugTestRecord *output) {
    FxZ63PortState *state = context;
    FxZ63ModuleWorker *worker = worker_at(state, index);
    if (!output || !worker) return FX_Z63_DEBUG_BOUNDS;
    FxZ63DebugModule module;
    if (!fx_z63_worker_snapshot(worker, &module)) return FX_Z63_DEBUG_NOT_READY;
    memset(output, 0, sizeof(*output));
    output->index = index;
    output->phase = module.phase;
    output->entered = module.entered;
    output->runtime_enabled = fx_z63_worker_runtime_enabled(worker);
    if (!state || !state->debug.preimage_ok) output->result = FX_Z63_DEBUG_INTEGRITY;
    else if (!module_allowed(module.name)) output->result = FX_Z63_DEBUG_DENIED;
    else if (module.phase == 4u) output->result = FX_Z63_DEBUG_INTEGRITY;
    else if (module.phase != 1u || !module.entered) output->result = FX_Z63_DEBUG_NOT_READY;
    else output->result = FX_Z63_DEBUG_OK;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_probe_allowed(void *context, uint32_t offset, uint32_t bytes,
                                    uint32_t write) {
    FxZ63PortState *state = context;
    if (!state || offset >= sizeof(state->debug.probe) ||
        bytes > sizeof(state->debug.probe) - offset)
        return FX_Z63_DEBUG_DENIED;
#if defined(__aarch64__)
    const uint64_t base = (uint64_t)(uintptr_t)&state->debug.probe[offset];
    const uint64_t end = base + bytes;
    if (base < FX_Z63_DEBUG_RAM_BEGIN || end > FX_Z63_DEBUG_RAM_END || end < base)
        return FX_Z63_DEBUG_DENIED;
    for (uint64_t page = base & ~UINT64_C(4095);; page += UINT64_C(4096)) {
        if (fx_card_boot_translation((uintptr_t)page, write) & 1u)
            return FX_Z63_DEBUG_DENIED;
        if (page >= ((end - 1u) & ~UINT64_C(4095))) break;
    }
#else
    (void)write;
#endif
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_gate_get(void *context, uint32_t feature_id,
                               FxZ63DebugGateRecord *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    memset(out, 0, sizeof(*out));
    out->feature_id = feature_id;
    out->master_on = atomic_load_explicit(&state->fenestra_master_on, memory_order_acquire) ? 1u : 0u;
    if (feature_id == FX_Z63_DEBUG_GATE_MASTER) {
        out->armed = state->fenestra_adapter.gate.armed_mask;
        out->visible = state->fenestra_adapter.gate.failed_arm_mask;
        out->persisted = state->fenestra_adapter.gate.count;
        return FX_Z63_DEBUG_OK;
    }
    const z63_extension_gate_t *gate = &state->fenestra_adapter.gate;
    for (uint32_t i = 0u; i < gate->count; ++i) {
        if (gate->entries[i].desc.id_code == feature_id) {
            out->armed = gate->entries[i].armed ? 1u : 0u;
            out->visible = gate->entries[i].row_visible ? 1u : 0u;
            out->persisted = gate->booted ? 1u : 0u;
            return FX_Z63_DEBUG_OK;
        }
    }
    return FX_Z63_DEBUG_BOUNDS;
}

static uint32_t probe_gate_set(void *context, uint32_t feature_id, uint32_t enable,
                               uint32_t persist, FxZ63DebugGateRecord *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    if (feature_id == FX_Z63_DEBUG_GATE_MASTER) {
        if (!atomic_load_explicit(&state->fenestra_booted, memory_order_acquire))
            return FX_Z63_DEBUG_NOT_READY;
        if (persist) {
            const int rc = fx_z63_fenestra_gate_set_master(state, enable ? 1 : 0);
            if (rc < 0) return FX_Z63_DEBUG_NOT_READY;
        } else {
            state->fenestra_adapter.gate.master_on = enable ? 1 : 0;
            atomic_store_explicit(&state->fenestra_master_on, enable ? 1u : 0u, memory_order_release);
            if (!enable) disable_locked(state, "gate master turned OFF (volatile)");
        }
        return probe_gate_get(context, feature_id, out);
    }
    if (persist) {
        const int rc = fx_z63_fenestra_gate_set_feature(state, feature_id, enable ? 1 : 0);
        if (rc < 0) return FX_Z63_DEBUG_NOT_READY;
        return probe_gate_get(context, feature_id, out);
    }
    z63_extension_gate_t *gate = &state->fenestra_adapter.gate;
    for (uint32_t i = 0u; i < gate->count; ++i) {
        z63_extension_entry_t *entry = &gate->entries[i];
        if (entry->desc.id_code != feature_id) continue;
        if (entry->desc.flags & Z63_EXT_FLAG_HIDDEN) return FX_Z63_DEBUG_DENIED;
        if (enable) {
            int rc = gate->port.feature_arm
                ? gate->port.feature_arm(gate->port.ctx, &entry->desc)
                : Z63_GATE_OK;
            entry->last_arm_result = rc;
            if (rc < 0) return FX_Z63_DEBUG_NOT_READY;
            entry->armed = 1u;
            gate->armed_mask |= (UINT32_C(1) << i);
            gate->failed_arm_mask &= ~(UINT32_C(1) << i);
            if (entry->row_bound && gate->port.menu_show) {
                (void)gate->port.menu_show(gate->port.ctx, entry->row_handle, 1);
                entry->row_visible = 1u;
            }
        } else {
            int rc = gate->port.feature_rollback
                ? gate->port.feature_rollback(gate->port.ctx, &entry->desc)
                : Z63_GATE_OK;
            entry->last_rollback_result = rc;
            if (rc < 0) return FX_Z63_DEBUG_NOT_READY;
            entry->armed = 0u;
            gate->armed_mask &= ~(UINT32_C(1) << i);
            if (entry->row_bound && gate->port.menu_show) {
                (void)gate->port.menu_show(gate->port.ctx, entry->row_handle, 0);
                entry->row_visible = 0u;
            }
        }
        memset(out, 0, sizeof(*out));
        out->feature_id = feature_id;
        out->master_on = atomic_load_explicit(&state->fenestra_master_on, memory_order_acquire) ? 1u : 0u;
        out->armed = entry->armed ? 1u : 0u;
        out->visible = entry->row_visible ? 1u : 0u;
        out->persisted = persist ? 1u : 0u;
        return FX_Z63_DEBUG_OK;
    }
    return FX_Z63_DEBUG_BOUNDS;
}

static uint32_t diag_append_str(char *buf, uint32_t cap, uint32_t pos, const char *text) {
    while (text && *text && pos + 1u < cap) buf[pos++] = *text++;
    return pos;
}

static uint32_t diag_append_u32(char *buf, uint32_t cap, uint32_t pos, uint32_t value) {
    char tmp[10];
    uint32_t n = 0u;
    do {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value && n < sizeof(tmp));
    while (n && pos + 1u < cap) buf[pos++] = tmp[--n];
    return pos;
}

static uint32_t diag_build(const FxZ63PortState *state, char *buf, uint32_t cap) {
    uint32_t pos = 0u;
    pos = diag_append_str(buf, cap, pos, "FENESTRA_DIAG v1\nmaster=");
    pos = diag_append_u32(buf, cap, pos,
                          atomic_load_explicit(&state->fenestra_master_on, memory_order_acquire) ? 1u : 0u);
    pos = diag_append_str(buf, cap, pos, " armed_mask=");
    pos = diag_append_u32(buf, cap, pos, state->fenestra_armed_mask);
    pos = diag_append_str(buf, cap, pos, " preimage=");
    pos = diag_append_u32(buf, cap, pos, state->debug.preimage_ok);
    pos = diag_append_str(buf, cap, pos, " logs=");
    pos = diag_append_u32(buf, cap, pos, state->debug.log_count);
    pos = diag_append_str(buf, cap, pos, "\n");
    for (uint32_t i = 0u; i < state->debug.log_count; ++i) {
        const FxZ63DebugLog *entry =
            &state->debug.logs[(state->debug.log_head + i) % FX_Z63_DEBUG_LOG_SLOTS];
        pos = diag_append_str(buf, cap, pos, "[");
        pos = diag_append_u32(buf, cap, pos, entry->sequence);
        pos = diag_append_str(buf, cap, pos, "] ");
        pos = diag_append_str(buf, cap, pos, entry->text);
        pos = diag_append_str(buf, cap, pos, "\n");
    }
    if (pos < cap) buf[pos] = 0;
    return pos;
}

static int build_card_path(const char *name, const char *suffix, char *out, uint32_t cap) {
    const uint32_t pfx_len = (uint32_t)(sizeof(DEBUG_CARD_PREFIX) - 1u);
    uint32_t name_len = 0u;
    while (name && name[name_len]) ++name_len;
    if (!fx_z63_debug_fs_valid_name(name, name_len)) return 0;
    uint32_t sfx_len = 0u;
    while (suffix && suffix[sfx_len]) ++sfx_len;
    if (pfx_len + name_len + sfx_len + 1u > cap) return 0;
    memcpy(out, DEBUG_CARD_PREFIX, pfx_len);
    memcpy(out + pfx_len, name, name_len);
    if (sfx_len) memcpy(out + pfx_len + name_len, suffix, sfx_len);
    out[pfx_len + name_len + sfx_len] = 0;
    return 1;
}

static uint32_t read_path_chunk(const char *path, uint64_t offset, uint32_t length,
                                uint8_t *out, uint32_t *actual, uint64_t *total_bytes,
                                uint32_t *crc_out, uint8_t sha_out[32]) {
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return FX_Z63_DEBUG_NOT_READY;
    int32_t fd = fx_card_boot_open(0, path, FX_TEXT_READ);
    if (fd < 0) return FX_Z63_DEBUG_NOT_READY;
    uint8_t scratch[FX_Z63_DEBUG_FS_CHUNK];
    uint64_t pos = 0u;
    uint32_t copied = 0u;
    uint32_t crc = UINT32_C(0xffffffff);
    FxSha256 sha;
    if (sha_out) fx_sha256_init(&sha);
    for (;;) {
        uint32_t got = 0u;
        uint32_t rc = fx_card_boot_read_native(0, fd, scratch, sizeof(scratch), &got);
        if (rc != 0u || got == 0u) break;
        if (crc_out) crc = fx_z63_debug_crc32_update(crc, scratch, got);
        if (sha_out) (void)fx_sha256_update(&sha, scratch, got);
        if (out && copied < length && pos + got > offset) {
            uint64_t start = offset > pos ? offset - pos : 0u;
            uint32_t avail = got - (uint32_t)start;
            uint32_t take = length - copied;
            if (take > avail) take = avail;
            memcpy(out + copied, scratch + start, take);
            copied += take;
        }
        pos += got;
    }
    (void)fx_card_boot_close(0, fd);
    if (actual) *actual = copied;
    if (total_bytes) *total_bytes = pos;
    if (crc_out) *crc_out = fx_z63_debug_crc32_final(crc);
    if (sha_out) fx_sha256_final(&sha, sha_out);
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_diag_dump(void *context, uint32_t flags, FxZ63DebugDiagInfo *out) {
    FxZ63PortState *state = context;
    (void)flags;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return FX_Z63_DEBUG_NOT_READY;
    char text[1024];
    const uint32_t len = diag_build(state, text, sizeof(text));
    int32_t fd = fx_z63_journal_native_open(DEBUG_DIAG_PATH, DEBUG_FS_OPEN_WRITE, 0u);
    if (fd < 0) return FX_Z63_DEBUG_NOT_READY;
    uint32_t written = 0u;
    uint32_t rc = fx_z63_journal_native_write(fd, text, len, &written, 0);
    (void)fx_card_boot_close(0, fd);
    if (rc != 0u || written != len) return FX_Z63_DEBUG_NOT_READY;
    out->total_bytes = len;
    out->crc32 = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff), (const uint8_t *)text, len));
    out->dumped = 1u;
    out->reserved = 0u;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_diag_read(void *context, uint32_t offset, uint32_t length,
                                uint8_t *out, uint32_t *actual, uint32_t *total_bytes,
                                uint32_t *crc32) {
    (void)context;
    uint64_t total = 0u;
    uint32_t rc = read_path_chunk(DEBUG_DIAG_PATH, offset, length, out, actual, &total, crc32, 0);
    if (total_bytes) *total_bytes = (uint32_t)(total > UINT32_MAX ? UINT32_MAX : total);
    return rc;
}

static uint32_t probe_flag_clear(void *context, uint32_t flags, FxZ63DebugFlagResult *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    memset(out, 0, sizeof(*out));
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return FX_Z63_DEBUG_NOT_READY;
    if (state->startup.owned) return FX_Z63_DEBUG_DENIED;
    int32_t fd = fx_card_boot_open(0, DEBUG_FLAG_PATH, FX_TEXT_READ);
    if (fd < 0) return FX_Z63_DEBUG_OK;
    out->existed = 1u;
    uint8_t buf[256];
    uint32_t got = 0u;
    (void)fx_card_boot_read_native(0, fd, buf, sizeof(buf), &got);
    (void)fx_card_boot_close(0, fd);
    if (flags & FX_Z63_DEBUG_FLAG_CLEAR_BACKUP) {
        int32_t bak = fx_z63_journal_native_open(DEBUG_FLAG_BAK_PATH, DEBUG_FS_OPEN_WRITE, 0u);
        if (bak < 0) return FX_Z63_DEBUG_NOT_READY;
        uint32_t written = 0u;
        uint32_t wrc = fx_z63_journal_native_write(bak, buf, got, &written, 0);
        (void)fx_card_boot_close(0, bak);
        if (wrc != 0u || written != got) return FX_Z63_DEBUG_NOT_READY;
        out->backed_up = 1u;
    }
    if (fx_z63_journal_native_remove(DEBUG_FLAG_PATH) != 0u)
        return FX_Z63_DEBUG_NOT_READY;
    out->cleared = 1u;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_fs_stat(void *context, const char *name, FxZ63DebugFsStat *out) {
    (void)context;
    char path[FX_Z63_DEBUG_FS_MAX_NAME + 24u];
    if (!out || !build_card_path(name, 0, path, sizeof(path))) return FX_Z63_DEBUG_DENIED;
    memset(out, 0, sizeof(*out));
    uint64_t total = 0u;
    uint32_t crc = 0u;
    uint8_t sha[32];
    uint32_t rc = read_path_chunk(path, 0u, 0u, 0, 0, &total, &crc, sha);
    if (rc != FX_Z63_DEBUG_OK) return FX_Z63_DEBUG_OK; /* exists=0 */
    out->size = total;
    out->exists = 1u;
    out->crc32 = crc;
    memcpy(out->sha256, sha, 32u);
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_fs_read_chunk(void *context, const char *name, uint64_t offset,
                                    uint32_t length, uint8_t *out, uint32_t *actual,
                                    uint64_t *total_bytes) {
    (void)context;
    char path[FX_Z63_DEBUG_FS_MAX_NAME + 24u];
    if (!build_card_path(name, 0, path, sizeof(path))) return FX_Z63_DEBUG_DENIED;
    return read_path_chunk(path, offset, length, out, actual, total_bytes, 0, 0);
}

static uint32_t probe_fs_write_begin(void *context, const char *name, uint64_t total_bytes) {
    (void)context;
    (void)total_bytes;
    if (fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return FX_Z63_DEBUG_NOT_READY;
    if (!build_card_path(name, ".TMP", debug_fs_active_tmp, sizeof(debug_fs_active_tmp)))
        return FX_Z63_DEBUG_DENIED;
    if (debug_fs_write_fd >= 0) return FX_Z63_DEBUG_BUSY;
    int32_t fd = fx_z63_journal_native_open(debug_fs_active_tmp, DEBUG_FS_OPEN_WRITE, 0u);
    if (fd < 0) return FX_Z63_DEBUG_NOT_READY;
    debug_fs_write_fd = fd;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_fs_write_chunk(void *context, const char *name, const uint8_t *data,
                                     uint32_t bytes) {
    (void)context;
    (void)name;
    if (debug_fs_write_fd < 0 || !data || !bytes) return FX_Z63_DEBUG_NOT_READY;
    uint32_t written = 0u;
    uint32_t rc = fx_z63_journal_native_write(debug_fs_write_fd, data, bytes, &written, 0);
    return (rc == 0u && written == bytes) ? FX_Z63_DEBUG_OK : FX_Z63_DEBUG_NOT_READY;
}

static uint32_t probe_fs_write_abort(void *context, const char *name) {
    (void)context;
    (void)name;
    if (debug_fs_write_fd >= 0) {
        (void)fx_card_boot_close(0, debug_fs_write_fd);
        debug_fs_write_fd = -1;
    }
    if (debug_fs_active_tmp[0]) {
        (void)fx_z63_journal_native_remove(debug_fs_active_tmp);
        debug_fs_active_tmp[0] = 0;
    }
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_fs_write_commit(void *context, const char *name, FxZ63DebugFsStat *out) {
    (void)context;
    (void)out;
    char dst[FX_Z63_DEBUG_FS_MAX_NAME + 24u];
    if (!build_card_path(name, 0, dst, sizeof(dst))) {
        (void)probe_fs_write_abort(context, name);
        return FX_Z63_DEBUG_DENIED;
    }
    if (debug_fs_write_fd >= 0) {
        (void)fx_card_boot_close(0, debug_fs_write_fd);
        debug_fs_write_fd = -1;
    }
    /* Atomic rename requires a verified C2.01 native rename binding. Fail closed
     * and delete .TMP until that address has a pinned preimage in C2.01. */
    if (!fx_z63_card_native_rename || fx_z63_card_native_rename(debug_fs_active_tmp, dst) != 0) {
        (void)probe_fs_write_abort(context, name);
        return FX_Z63_DEBUG_UNSUPPORTED;
    }
    debug_fs_active_tmp[0] = 0;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_ui_tap(void *context, uint32_t norm_x, uint32_t norm_y,
                             uint32_t action, FxZ63DebugUiTap *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    /* C2.01 touch injection address is intentionally unconfirmed. Never call blindly. */
    if (!fx_z63_ui_tap_preimage_ok || !fx_z63_ui_tap_preimage_ok())
        return FX_Z63_DEBUG_UNSUPPORTED;
    if (!fx_z63_ui_tap_inject || !fx_z63_ui_tap_inject(norm_x, norm_y, action))
        return FX_Z63_DEBUG_INTEGRITY;
    out->norm_x = norm_x;
    out->norm_y = norm_y;
    out->action = action;
    out->injected = 1u;
    out->preimage_ok = 1u;
    return FX_Z63_DEBUG_OK;
}

static int page_allowed(uint32_t page_id) {
    return page_id == 690u || page_id == 0x7000u || page_id == 0x7004u ||
           page_id == 0x7005u || page_id == 0x7006u;
}

static uint32_t probe_ui_goto(void *context, uint32_t page_id, FxZ63DebugUiGoto *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    if (!page_allowed(page_id)) return FX_Z63_DEBUG_DENIED;
    if (!state->debug.preimage_ok || !debug_runtime_words_ok())
        return FX_Z63_DEBUG_INTEGRITY;
    out->page_id = page_id;
    out->preimage_ok = 1u;
    if (!fx_z63_menu_navigate(page_id)) return FX_Z63_DEBUG_NOT_READY;
    out->accepted = 1u;
    debug_last_page_id = page_id;
    return FX_Z63_DEBUG_OK;
}

static uint32_t probe_ui_state(void *context, FxZ63DebugUiState *out) {
    FxZ63PortState *state = context;
    if (!state || !out) return FX_Z63_DEBUG_ARGUMENT;
    memset(out, 0, sizeof(*out));
    FxZ63DebugMenu menu;
    const int has_menu = fx_z63_menu_snapshot(&menu);
    out->page_id = debug_last_page_id;
    out->selected_row = 0u;
    out->rows = has_menu ? menu.rows : 0u;
    out->master_on = atomic_load_explicit(&state->fenestra_master_on, memory_order_acquire) ? 1u : 0u;
    out->armed_mask = state->fenestra_armed_mask;
    out->preimage_ok = state->debug.preimage_ok;
    out->flags = (has_menu && menu.installed ? FX_Z63_DEBUG_UI_FLAG_MENU_INSTALLED : 0u) |
                 ((fx_z63_ui_tap_preimage_ok && fx_z63_ui_tap_preimage_ok())
                      ? FX_Z63_DEBUG_UI_FLAG_TAP_CONFIRMED
                      : 0u) |
                 (state->debug.preimage_ok ? FX_Z63_DEBUG_UI_FLAG_GOTO_CONFIRMED : 0u) |
                 (state->debug.preimage_ok ? FX_Z63_DEBUG_UI_FLAG_KEY_CONFIRMED : 0u);
    return FX_Z63_DEBUG_OK;
}

uint32_t fx_z63_debug_port_request(FxZ63PortState *state, const uint8_t *input,
                                   uint32_t input_bytes, uint8_t *output,
                                   uint32_t *output_bytes) {
    if (!state || !output || !output_bytes) return FX_PTP_ARGUMENT;
    if (!master_allowed(state)) return FX_PTP_CLOSED;
    if (!debug_runtime_words_ok() || !fx_z63_ptp_ready()) {
        fx_ptp_enable(&state->ptp, 0);
        state->debug.enabled = 0u;
        state->debug.preimage_ok = 0u;
        return FX_PTP_CLOSED;
    }
    const uint32_t capacity = *output_bytes;
    *output_bytes = 0u;
    FxZ63DebugBackend backend = {
        state, probe_time, probe_registers, probe_read_memory,
        probe_module_count, probe_module_get, probe_menu,
        probe_remote_key, probe_remote_toggle, probe_remote_test, probe_probe_allowed,
        probe_gate_get, probe_gate_set, probe_diag_dump, probe_diag_read, probe_flag_clear,
        probe_fs_stat, probe_fs_read_chunk,
        probe_fs_write_begin, probe_fs_write_chunk, probe_fs_write_commit, probe_fs_write_abort,
        probe_ui_tap, probe_ui_goto, probe_ui_state,
    };
    FxZ63DebugMenu menu;
    state->debug.menu_ready =
        probe_menu(state, &menu) == FX_Z63_DEBUG_OK ? 1u : 0u;
    uint32_t produced = 0u;
    const uint32_t result = fx_z63_debug_request(&state->debug, &backend, input, input_bytes,
                                                 output, capacity, &produced);
    if (result != FX_Z63_DEBUG_OK) return FX_PTP_ARGUMENT;
    *output_bytes = produced;
    return FX_PTP_OK;
}

FxResult fx_z63_debug_resource(FxZ63PortState *state, uint32_t operation,
                               FxPlatformOwner *owner, uint64_t token, uint64_t *cookie,
                               const FxServiceRequest *request, FxServiceReply *reply) {
    if (!state || !owner || !cookie || !request || !reply) return FX_ARGUMENT;
    lock(state);
    FxResult result = FX_OK;
    if (operation == FX_RESOURCE_ATTACH) {
        if (!token) result = FX_ARGUMENT;
        else if (state->debug.attached) {
            if (binding_match(state, owner, token)) *cookie = token;
            else result = FX_BUSY;
        }
        else if (!master_allowed(state)) result = FX_CAPABILITY;
        else if (!fx_z63_ptp_ready()) result = FX_INTEGRITY;
        else if (!fx_z63_port_admits_modules()) result = FX_INTERRUPTED;
        else {
            state->debug_owner = (uintptr_t)owner;
            state->debug_token = token;
            state->debug.attached = 1u;
            state->debug.enabled = 0u;
            state->debug.trigger_pending = 0u;
            state->debug.trigger_action = 0u;
            *cookie = token;
            fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                             "module binding attached; debug bridge disabled");
        }
    } else if (operation == FX_RESOURCE_DETACH || operation == FX_RESOURCE_PANIC) {
        if (!binding_match(state, owner, token)) {
            result = state->debug.attached ? FX_STALE : FX_OK;
        } else {
            fx_ptp_enable(&state->ptp, 0);
            state->debug.enabled = 0u;
            state->debug.attached = 0u;
            state->debug.trigger_pending = 0u;
            state->debug.trigger_action = 0u;
            state->debug_owner = 0u;
            state->debug_token = 0u;
            resume_workers(state);
            if (operation == FX_RESOURCE_DETACH) *cookie = 0u;
            fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                             operation == FX_RESOURCE_PANIC
                                 ? "module panic revoked debug bridge"
                                 : "module binding detached; bridge disabled");
        }
    } else if (operation != FX_RESOURCE_CALL) {
        result = FX_CAPABILITY;
    } else if (!state->debug.attached || !binding_match(state, owner, token)) {
        result = FX_STALE;
    } else {
        const uint32_t command = (uint32_t)request->arg[2];
        if (command == FX_Z63_DEBUG_BIND_STATUS) {
            result = copy_status(state, reply);
        } else if (command == FX_Z63_DEBUG_BIND_ENABLE) {
            if (request->bytes || request->arg[3]) result = FX_ARGUMENT;
            else if (!master_allowed(state)) result = FX_CAPABILITY;
            else if (!fx_z63_ptp_ready() || fx_card_port_boot_aborted())
                result = FX_INTEGRITY;
            else {
                if (!state->debug.enabled) {
                    fx_ptp_enable(&state->ptp, 1);
                    state->debug.enabled =
                        atomic_load_explicit(&state->ptp.enabled,
                                             memory_order_acquire) ? 1u : 0u;
                    state->debug.trigger_pending = 0u;
                    state->debug.trigger_action = 0u;
                    if (state->debug.enabled)
                        fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                                         "USB debug enabled; Flash/NVM writes prohibited");
                }
                result = state->debug.enabled ? copy_status(state, reply) : FX_STATE;
            }
        } else if (command == FX_Z63_DEBUG_BIND_DISABLE) {
            if (request->bytes || request->arg[3]) result = FX_ARGUMENT;
            else {
                fx_ptp_enable(&state->ptp, 0);
                state->debug.enabled = 0u;
                state->debug.trigger_pending = 0u;
                state->debug.trigger_action = 0u;
                resume_workers(state);
                result = copy_status(state, reply);
                fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                                 "USB debug disabled; session closed");
            }
        } else if (command == FX_Z63_DEBUG_BIND_POLL) {
            if (request->bytes || request->arg[3]) result = FX_ARGUMENT;
            else if (!master_allowed(state)) {
                disable_locked(state, "Fenestra master switch OFF; poll denied");
                result = FX_CAPABILITY;
            } else {
                if (state->debug.enabled) fx_z63_ptp_poll();
                result = copy_status(state, reply);
            }
        } else if (command == FX_Z63_DEBUG_BIND_ACK_TRIGGER) {
            if (request->bytes != sizeof(FxZ63DebugTriggerAck) || request->arg[3])
                result = FX_ARGUMENT;
            else {
                FxZ63DebugTriggerAck ack;
                memcpy(&ack, request->data, sizeof(ack));
                const uint32_t status = fx_z63_debug_ack_trigger(
                    &state->debug, ack.sequence, ack.result);
                result = status == FX_Z63_DEBUG_OK ? FX_OK :
                         status == FX_Z63_DEBUG_ARGUMENT ? FX_ARGUMENT :
                         status == FX_Z63_DEBUG_STALE ? FX_STALE : FX_STATE;
                if (result == FX_OK) {
                    result = copy_status(state, reply);
                    fx_z63_debug_log(&state->debug, FX_Z63_LOG_INFO, now_ms(),
                                     ack.result ? "host trigger failed" : "host trigger complete");
                }
            }
        } else {
            result = FX_CAPABILITY;
        }
    }
    unlock(state);
    return result;
}
