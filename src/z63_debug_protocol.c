#include "z63_debug_bridge.h"
#include "fenestra_memory.h"
#include "fenestra_sha256.h"

static uint16_t get16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}
static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    for (uint32_t i = 0; i < 4u; ++i)
        p[i] = (uint8_t)(v >> (8u * i));
}
static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}
static void copy_string(char *out, uint32_t capacity, const char *text) {
    uint32_t i = 0u;
    if (!out || !capacity) return;
    if (text) {
        for (; i + 1u < capacity && text[i]; ++i) out[i] = text[i];
        for (; i < capacity; ++i) out[i] = 0;
    } else {
        for (; i < capacity; ++i) out[i] = 0;
    }
}

void fx_z63_debug_init(FxZ63DebugState *state) {
    if (state) memset(state, 0, sizeof(*state));
}

void fx_z63_debug_log(FxZ63DebugState *state, uint32_t level, uint32_t time_ms,
                      const char *text) {
    if (!state || !text) return;
    if (state->log_count == FX_Z63_DEBUG_LOG_SLOTS) {
        state->log_head = (state->log_head + 1u) % FX_Z63_DEBUG_LOG_SLOTS;
        --state->log_count;
        if (state->log_dropped != UINT32_MAX) ++state->log_dropped;
    }
    if (state->next_log_sequence == UINT32_MAX) return;
    const uint32_t slot = (state->log_head + state->log_count) % FX_Z63_DEBUG_LOG_SLOTS;
    FxZ63DebugLog *entry = &state->logs[slot];
    memset(entry, 0, sizeof(*entry));
    entry->sequence = ++state->next_log_sequence;
    entry->time_ms = time_ms;
    entry->level = level;
    copy_string(entry->text, sizeof(entry->text), text);
    while (entry->bytes + 1u < sizeof(entry->text) && entry->text[entry->bytes])
        ++entry->bytes;
    ++state->log_count;
}

void fx_z63_debug_binding_status(const FxZ63DebugState *state,
                                 FxZ63DebugBindingStatus *status) {
    if (!status) return;
    memset(status, 0, sizeof(*status));
    if (!state) return;
    status->version = FX_Z63_DEBUG_BINDING_VERSION;
    status->enable = state->enabled;
    status->attached = state->attached;
    status->trigger_sequence = state->trigger_pending;
    status->trigger_action = state->trigger_action;
    status->completed_sequence = state->trigger_completed;
    status->completed_result = state->trigger_result;
}

uint32_t fx_z63_debug_queue_trigger(FxZ63DebugState *state, uint32_t action) {
    if (!state || (action != FX_Z63_DEBUG_TRIGGER_SELFTEST &&
                   action != FX_Z63_DEBUG_TRIGGER_UI_REFRESH))
        return FX_Z63_DEBUG_ARGUMENT;
    if (!state->attached || !state->enabled || !state->preimage_ok)
        return FX_Z63_DEBUG_NOT_READY;
    if (state->trigger_pending) return FX_Z63_DEBUG_BUSY;
    uint32_t next = state->trigger_sequence + 1u;
    if (!next) next = 1u;
    state->trigger_sequence = next;
    state->trigger_action = action;
    state->trigger_pending = next;
    return FX_Z63_DEBUG_OK;
}

uint32_t fx_z63_debug_ack_trigger(FxZ63DebugState *state, uint32_t sequence,
                                  uint32_t result) {
    if (!state || !state->attached || !state->enabled) return FX_Z63_DEBUG_NOT_READY;
    if (!sequence || sequence != state->trigger_pending || result > 1u)
        return FX_Z63_DEBUG_STALE;
    state->trigger_completed = sequence;
    state->trigger_result = result;
    state->trigger_pending = 0u;
    state->trigger_action = 0u;
    return FX_Z63_DEBUG_OK;
}

static uint32_t module_count(const FxZ63DebugBackend *backend) {
    return backend && backend->module_count ? backend->module_count(backend->context) : 0u;
}

static void fill_status(const FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                        uint8_t *out) {
    const uint32_t total = module_count(backend);
    uint32_t active = 0u;
    for (uint32_t i = 0u; backend && backend->module_get && i < total; ++i) {
        FxZ63DebugModule module;
        memset(&module, 0, sizeof(module));
        if (backend->module_get(backend->context, i, &module) == FX_Z63_DEBUG_OK &&
            module.phase == 1u)
            ++active;
    }
    FxZ63DebugStatus status = {
        FX_Z63_DEBUG_PROTOCOL_VERSION, 0u,
        (uint32_t)(state->attached && state->enabled && state->preimage_ok), state->enabled,
        state->attached, total, active, state->log_count,
        state->log_dropped, state->trigger_sequence, state->trigger_completed,
        state->trigger_result, state->menu_ready, state->preimage_ok,
    };
    put32(out, status.protocol);
    put32(out + 4, status.read_only);
    put32(out + 8, status.write_enabled);
    put32(out + 12, status.enabled);
    put32(out + 16, status.attached);
    put32(out + 20, status.module_count);
    put32(out + 24, status.module_active);
    put32(out + 28, status.log_count);
    put32(out + 32, status.log_dropped);
    put32(out + 36, status.trigger_sequence);
    put32(out + 40, status.completed_sequence);
    put32(out + 44, status.completed_result);
    put32(out + 48, status.menu_ready);
    put32(out + 52, status.preimage_ok);
}

static uint32_t handle_registers(const FxZ63DebugBackend *backend, uint8_t *out,
                                 uint32_t *bytes) {
    uint64_t values[10] = {0};
    if (!backend || !backend->registers) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t result = backend->registers(backend->context, values);
    if (result != FX_Z63_DEBUG_OK) return result;
    for (uint32_t i = 0u; i < 10u; ++i) put64(out + i * 8u, values[i]);
    *bytes = 80u;
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_memory(const FxZ63DebugBackend *backend, uint64_t address,
                              uint32_t length, uint8_t *out, uint32_t *bytes) {
    if (!length || length > FX_Z63_DEBUG_MEMORY_CHUNK) return FX_Z63_DEBUG_ARGUMENT;
    if (address < FX_Z63_DEBUG_RAM_BEGIN || address > FX_Z63_DEBUG_RAM_END ||
        length > FX_Z63_DEBUG_RAM_END - address)
        return FX_Z63_DEBUG_DENIED;
    if (!backend || !backend->read_memory) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t result = backend->read_memory(backend->context, address, out, length);
    if (result == FX_Z63_DEBUG_OK) *bytes = length;
    return result;
}

static uint32_t handle_modules(const FxZ63DebugBackend *backend, uint32_t cursor,
                               uint32_t limit, uint8_t *out, uint32_t *bytes) {
    if (!limit || limit > FX_Z63_DEBUG_MODULE_PAGE) return FX_Z63_DEBUG_ARGUMENT;
    const uint32_t total = module_count(backend);
    put32(out, total);
    put32(out + 4, 0u);
    uint32_t count = 0u;
    if (cursor < total && backend && backend->module_get) {
        for (; count < limit && count < total - cursor; ++count) {
            FxZ63DebugModule module;
            memset(&module, 0, sizeof(module));
            const uint32_t result =
                backend->module_get(backend->context, cursor + count, &module);
            if (result != FX_Z63_DEBUG_OK) {
                put32(out + 4, count);
                *bytes = 8u + count * FX_Z63_DEBUG_MODULE_RECORD;
                return result;
            }
            uint8_t *record = out + 8u + count * FX_Z63_DEBUG_MODULE_RECORD;
            memset(record, 0, FX_Z63_DEBUG_MODULE_RECORD);
            memcpy(record, module.name, sizeof(module.name));
            memcpy(record + 16u, module.digest, sizeof(module.digest));
            put32(record + 48u, module.phase);
            put32(record + 52u, module.entered);
            put32(record + 56u, module.ui_puts);
            put32(record + 60u, module.bytes);
        }
    }
    put32(out + 4, count);
    *bytes = 8u + count * FX_Z63_DEBUG_MODULE_RECORD;
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_logs(const FxZ63DebugState *state, uint64_t after,
                            uint32_t limit, uint8_t *out, uint32_t *bytes) {
    if (!limit || limit > 8u) return FX_Z63_DEBUG_ARGUMENT;
    uint32_t count = 0u;
    uint32_t last = 0u;
    uint8_t *records = out + 16u;
    for (uint32_t i = 0u; i < state->log_count && count < limit; ++i) {
        const FxZ63DebugLog *entry =
            &state->logs[(state->log_head + i) % FX_Z63_DEBUG_LOG_SLOTS];
        if (entry->sequence <= after) continue;
        uint8_t *record = records + count * FX_Z63_DEBUG_LOG_RECORD;
        put32(record, entry->sequence);
        put32(record + 4, entry->time_ms);
        put32(record + 8, entry->level);
        put32(record + 12, entry->bytes);
        memcpy(record + 16u, entry->text, sizeof(entry->text));
        last = entry->sequence;
        ++count;
    }
    put64(out, (uint64_t)last);
    put32(out + 8, state->log_dropped);
    put32(out + 12, count);
    *bytes = 16u + count * FX_Z63_DEBUG_LOG_RECORD;
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_menu(const FxZ63DebugBackend *backend, uint8_t *out,
                            uint32_t *bytes) {
    FxZ63DebugMenu menu;
    memset(&menu, 0, sizeof(menu));
    uint32_t result = FX_Z63_DEBUG_UNSUPPORTED;
    if (backend && backend->menu_get) result = backend->menu_get(backend->context, &menu);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, menu.installed);
    put32(out + 4, menu.rows);
    put32(out + 8, menu.catalog);
    put32(out + 12, menu.reserved);
    put64(out + 16, menu.page_identity);
    put64(out + 24, menu.descriptor);
    *bytes = 32u;
    return FX_Z63_DEBUG_OK;
}

static int mutation_allowed(const FxZ63DebugState *state) {
    return state && state->attached && state->enabled && state->preimage_ok;
}

static uint32_t handle_remote_key(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                  uint32_t code, uint8_t *out, uint32_t *bytes) {
    if (code < FX_Z63_DEBUG_KEY_UP || code > FX_Z63_DEBUG_KEY_BACK)
        return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->remote_key) return FX_Z63_DEBUG_UNSUPPORTED;
    uint32_t mask = 0u;
    const uint32_t result = backend->remote_key(backend->context, code, &mask);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, code);
    put32(out + 4, mask);
    put32(out + 8, 1u);
    put32(out + 12, 0u);
    *bytes = sizeof(FxZ63DebugRemoteKey);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "remote key injected");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_remote_toggle(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                     uint32_t index, uint32_t enabled, uint8_t *out,
                                     uint32_t *bytes) {
    if (enabled > 1u) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->remote_toggle) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t total = module_count(backend);
    if (index >= total) return FX_Z63_DEBUG_BOUNDS;
    FxZ63DebugToggle toggle;
    memset(&toggle, 0, sizeof(toggle));
    const uint32_t result =
        backend->remote_toggle(backend->context, index, enabled, &toggle);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, toggle.index);
    put32(out + 4, toggle.enabled);
    put32(out + 8, toggle.applied);
    put32(out + 12, toggle.phase);
    put32(out + 16, toggle.entered);
    put32(out + 20, toggle.reserved);
    *bytes = sizeof(toggle);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     enabled ? "module runtime enabled" : "module runtime paused");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_remote_test(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                   uint32_t target, uint8_t *out, uint32_t *bytes) {
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->remote_test) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t total = module_count(backend);
    if (target == FX_Z63_DEBUG_TEST_ALL) {
        if (total > FX_Z63_DEBUG_TEST_PAGE) return FX_Z63_DEBUG_BOUNDS;
    } else if (target >= total) {
        return FX_Z63_DEBUG_BOUNDS;
    }
    uint32_t first = target == FX_Z63_DEBUG_TEST_ALL ? 0u : target;
    uint32_t count = target == FX_Z63_DEBUG_TEST_ALL ? total : 1u;
    if (count == 0u) return FX_Z63_DEBUG_NOT_READY;
    put32(out, count);
    put32(out + 4, 0u);
    put32(out + 8, 0u);
    put32(out + 12, FX_Z63_DEBUG_TEST_HEALTH);
    uint32_t passed = 0u;
    uint32_t failed = 0u;
    for (uint32_t i = 0u; i < count; ++i) {
        FxZ63DebugTestRecord record;
        memset(&record, 0, sizeof(record));
        const uint32_t index = first + i;
        const uint32_t result = backend->remote_test(backend->context, index, &record);
        if (result != FX_Z63_DEBUG_OK) {
            memset(&record, 0, sizeof(record));
            record.index = index;
            record.result = result;
        }
        if (record.result == FX_Z63_DEBUG_OK) ++passed;
        else ++failed;
        uint8_t *row = out + 16u + i * sizeof(record);
        put32(row, record.index);
        put32(row + 4, record.result);
        put32(row + 8, record.phase);
        put32(row + 12, record.entered);
        put32(row + 16, record.runtime_enabled);
        put32(row + 20, record.reserved);
    }
    put32(out + 4, passed);
    put32(out + 8, failed);
    *bytes = 16u + count * sizeof(FxZ63DebugTestRecord);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_config(const FxZ63DebugState *state, uint32_t key, uint32_t value,
                              int write, uint8_t *out, uint32_t *bytes) {
    if (key >= FX_Z63_DEBUG_CONFIG_SLOTS) return FX_Z63_DEBUG_BOUNDS;
    if (write) {
        if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
        ((FxZ63DebugState *)state)->config[key] = value;
    }
    put32(out, key);
    put32(out + 4, write ? value : state->config[key]);
    put32(out + 8, 3u);
    put32(out + 12, 0u);
    *bytes = sizeof(FxZ63DebugConfigRecord);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_probe(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                             uint32_t offset, uint32_t length, const uint8_t *payload,
                             int write, uint8_t *out, uint32_t *bytes) {
    if (!length || length > FX_Z63_DEBUG_MAX_PAYLOAD ||
        offset >= FX_Z63_DEBUG_PROBE_BYTES ||
        length > FX_Z63_DEBUG_PROBE_BYTES - offset)
        return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->probe_allowed) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t result =
        backend->probe_allowed(backend->context, offset, length, write ? 1u : 0u);
    if (result != FX_Z63_DEBUG_OK) return result;
    if (write) {
        if (!payload) return FX_Z63_DEBUG_ARGUMENT;
        memcpy(state->probe + offset, payload, length);
        put32(out, offset);
        put32(out + 4, length);
        *bytes = 8u;
    } else {
        memcpy(out, state->probe + offset, length);
        *bytes = length;
    }
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_trigger(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                               uint32_t action, uint8_t *out, uint32_t *bytes) {
    const uint32_t result = fx_z63_debug_queue_trigger(state, action);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, state->trigger_pending);
    put32(out + 4, action);
    *bytes = 8u;
    fx_z63_debug_log(state, 1u,
                     backend && backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "host trigger queued");
    return FX_Z63_DEBUG_OK;
}

static char ascii_upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c;
}

static int ext_equals(const char *ext, const char *allowed) {
    uint32_t i = 0u;
    for (; allowed[i]; ++i) {
        if (!ext[i] || ascii_upper(ext[i]) != ascii_upper(allowed[i])) return 0;
    }
    return ext[i] == 0;
}

int fx_z63_debug_fs_valid_name(const char *name, uint32_t length) {
    static const char *const allowed[] = {
        ".CFG", ".TXT", ".LOG", ".BIN", ".WLM", ".HIF", ".JSON", ".0",
    };
    if (!name || !length || length >= FX_Z63_DEBUG_FS_MAX_NAME) return 0;
    if (name[0] == '.') return 0;
    uint32_t last_dot = UINT32_MAX;
    for (uint32_t i = 0u; i < length; ++i) {
        const unsigned char ch = (unsigned char)name[i];
        if (ch <= 0x20u || ch >= 0x7fu) return 0;
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' ||
            ch == '"' || ch == '<' || ch == '>' || ch == '|')
            return 0;
        if (ch == '.' && i + 1u < length && name[i + 1u] == '.') return 0;
        if (ch == '.') last_dot = i;
    }
    if (name[length - 1u] == '.') return 0;
    if (last_dot == UINT32_MAX || last_dot == 0u || last_dot + 1u >= length) return 0;
    char ext[16];
    uint32_t ext_len = length - last_dot;
    if (ext_len >= sizeof(ext)) return 0;
    memcpy(ext, name + last_dot, ext_len);
    ext[ext_len] = 0;
    for (uint32_t i = 0u; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (ext_equals(ext, allowed[i])) return 1;
    }
    return 0;
}

uint32_t fx_z63_debug_crc32_update(uint32_t crc, const uint8_t *data, uint32_t bytes) {
    uint32_t c = crc;
    for (uint32_t i = 0u; i < bytes; ++i) {
        c ^= data[i];
        for (uint32_t bit = 0u; bit < 8u; ++bit) {
            uint32_t mask = (uint32_t)(-(int32_t)(c & 1u));
            c = (c >> 1) ^ (UINT32_C(0xedb88320) & mask);
        }
    }
    return c;
}

uint32_t fx_z63_debug_crc32_final(uint32_t crc) {
    return ~crc;
}

static void fs_sha_save(FxZ63DebugFsWriteState *ws, const FxSha256 *sha) {
    memcpy(ws->sha_state, sha->state, sizeof(ws->sha_state));
    ws->sha_bytes = sha->bytes;
    ws->sha_used = sha->used;
    memcpy(ws->sha_tail, sha->tail, sizeof(ws->sha_tail));
}

static void fs_sha_load(const FxZ63DebugFsWriteState *ws, FxSha256 *sha) {
    memcpy(sha->state, ws->sha_state, sizeof(sha->state));
    sha->bytes = ws->sha_bytes;
    sha->used = ws->sha_used;
    memcpy(sha->tail, ws->sha_tail, sizeof(sha->tail));
}

static void put_gate_record(uint8_t *out, const FxZ63DebugGateRecord *rec) {
    put32(out, rec->feature_id);
    put32(out + 4, rec->master_on);
    put32(out + 8, rec->armed);
    put32(out + 12, rec->visible);
    put32(out + 16, rec->persisted);
    put32(out + 20, rec->reserved);
}

static void put_fs_stat(uint8_t *out, const FxZ63DebugFsStat *st) {
    put64(out, st->size);
    put32(out + 8, st->exists);
    put32(out + 12, st->flags);
    put32(out + 16, st->crc32);
    put32(out + 20, st->reserved);
    memcpy(out + 24, st->sha256, 32u);
}

static uint32_t handle_gate_get(const FxZ63DebugBackend *backend, uint32_t feature_id,
                                uint8_t *out, uint32_t *bytes) {
    if (feature_id != FX_Z63_DEBUG_GATE_MASTER && feature_id >= 24u)
        return FX_Z63_DEBUG_BOUNDS;
    if (!backend || !backend->gate_get) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugGateRecord rec;
    memset(&rec, 0, sizeof(rec));
    const uint32_t result = backend->gate_get(backend->context, feature_id, &rec);
    if (result != FX_Z63_DEBUG_OK) return result;
    put_gate_record(out, &rec);
    *bytes = sizeof(rec);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_gate_set(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                uint32_t feature_id, uint32_t flags, uint8_t *out,
                                uint32_t *bytes) {
    if (feature_id != FX_Z63_DEBUG_GATE_MASTER && feature_id >= 24u)
        return FX_Z63_DEBUG_BOUNDS;
    if (flags & ~(FX_Z63_DEBUG_GATE_FLAG_ENABLE | FX_Z63_DEBUG_GATE_FLAG_PERSIST))
        return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->gate_set) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t enable = (flags & FX_Z63_DEBUG_GATE_FLAG_ENABLE) ? 1u : 0u;
    const uint32_t persist = (flags & FX_Z63_DEBUG_GATE_FLAG_PERSIST) ? 1u : 0u;
    FxZ63DebugGateRecord rec;
    memset(&rec, 0, sizeof(rec));
    const uint32_t result = backend->gate_set(backend->context, feature_id, enable, persist, &rec);
    if (result != FX_Z63_DEBUG_OK) return result;
    put_gate_record(out, &rec);
    *bytes = sizeof(rec);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     enable ? "gate enabled" : "gate disabled");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_diag_dump(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                 uint32_t flags, uint8_t *out, uint32_t *bytes) {
    if (flags) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->diag_dump) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugDiagInfo info;
    memset(&info, 0, sizeof(info));
    const uint32_t result = backend->diag_dump(backend->context, flags, &info);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, info.total_bytes);
    put32(out + 4, info.crc32);
    put32(out + 8, info.dumped);
    put32(out + 12, info.reserved);
    *bytes = sizeof(info);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "diag dumped to DIAG.TXT");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_diag_read(const FxZ63DebugBackend *backend, uint32_t offset,
                                 uint32_t length, uint8_t *out, uint32_t *bytes) {
    if (!length || length > FX_Z63_DEBUG_FS_CHUNK) return FX_Z63_DEBUG_ARGUMENT;
    if (!backend || !backend->diag_read) return FX_Z63_DEBUG_UNSUPPORTED;
    uint32_t actual = 0u, total = 0u, crc = 0u;
    const uint32_t result = backend->diag_read(backend->context, offset, length,
                                               out + sizeof(FxZ63DebugChunkHeader),
                                               &actual, &total, &crc);
    if (result != FX_Z63_DEBUG_OK) return result;
    if (actual > length) return FX_Z63_DEBUG_INTEGRITY;
    put32(out, offset);
    put32(out + 4, actual);
    put32(out + 8, total);
    put32(out + 12, crc);
    *bytes = sizeof(FxZ63DebugChunkHeader) + actual;
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_flag_clear(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                  uint32_t flags, uint8_t *out, uint32_t *bytes) {
    if (flags & ~FX_Z63_DEBUG_FLAG_CLEAR_BACKUP) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->flag_clear) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugFlagResult res;
    memset(&res, 0, sizeof(res));
    const uint32_t result = backend->flag_clear(backend->context, flags, &res);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, res.existed);
    put32(out + 4, res.backed_up);
    put32(out + 8, res.cleared);
    put32(out + 12, res.reserved);
    *bytes = sizeof(res);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     res.cleared ? "residual flag cleared" : "flag clear checked");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_fs_stat(const FxZ63DebugBackend *backend, const uint8_t *payload,
                               uint32_t name_len, uint8_t *out, uint32_t *bytes) {
    if (!fx_z63_debug_fs_valid_name((const char *)payload, name_len))
        return FX_Z63_DEBUG_DENIED;
    if (!backend || !backend->fs_stat) return FX_Z63_DEBUG_UNSUPPORTED;
    char name[FX_Z63_DEBUG_FS_MAX_NAME];
    memcpy(name, payload, name_len);
    name[name_len] = 0;
    FxZ63DebugFsStat st;
    memset(&st, 0, sizeof(st));
    const uint32_t result = backend->fs_stat(backend->context, name, &st);
    if (result != FX_Z63_DEBUG_OK) return result;
    put_fs_stat(out, &st);
    *bytes = sizeof(st);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_fs_read_chunk(const FxZ63DebugBackend *backend, uint32_t length,
                                     uint64_t offset, const uint8_t *payload,
                                     uint32_t name_len, uint8_t *out, uint32_t *bytes) {
    if (!length || length > FX_Z63_DEBUG_FS_CHUNK) return FX_Z63_DEBUG_ARGUMENT;
    if (!fx_z63_debug_fs_valid_name((const char *)payload, name_len))
        return FX_Z63_DEBUG_DENIED;
    if (!backend || !backend->fs_read_chunk) return FX_Z63_DEBUG_UNSUPPORTED;
    char name[FX_Z63_DEBUG_FS_MAX_NAME];
    memcpy(name, payload, name_len);
    name[name_len] = 0;
    uint32_t actual = 0u;
    uint64_t total = 0u;
    const uint32_t result = backend->fs_read_chunk(backend->context, name, offset, length,
                                                   out + sizeof(FxZ63DebugChunkHeader),
                                                   &actual, &total);
    if (result != FX_Z63_DEBUG_OK) return result;
    if (actual > length) return FX_Z63_DEBUG_INTEGRITY;
    const uint32_t chunk_crc = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff),
                                  out + sizeof(FxZ63DebugChunkHeader), actual));
    put32(out, (uint32_t)offset);
    put32(out + 4, actual);
    put32(out + 8, (uint32_t)(total > UINT32_MAX ? UINT32_MAX : total));
    put32(out + 12, chunk_crc);
    *bytes = sizeof(FxZ63DebugChunkHeader) + actual;
    return FX_Z63_DEBUG_OK;
}

static void fs_write_reset(FxZ63DebugState *state) {
    memset(&state->fs_write, 0, sizeof(state->fs_write));
}

static uint32_t handle_fs_write_begin(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                      const uint8_t *payload, uint32_t payload_bytes,
                                      uint8_t *out, uint32_t *bytes) {
    if (payload_bytes != sizeof(FxZ63DebugFsBegin)) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (state->fs_write.active) return FX_Z63_DEBUG_BUSY;
    if (!backend || !backend->fs_write_begin) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint64_t total = get64(payload);
    const uint32_t expected_crc = get32(payload + 8);
    const uint32_t check_mode = get32(payload + 12);
    const uint32_t name_len = get32(payload + 16);
    const uint32_t reserved = get32(payload + 20);
    if (reserved || total > FX_Z63_DEBUG_FS_MAX_FILE_BYTES) return FX_Z63_DEBUG_BOUNDS;
    if (!(check_mode & (FX_Z63_DEBUG_FS_CHECK_CRC32 | FX_Z63_DEBUG_FS_CHECK_SHA256)) ||
        (check_mode & ~(FX_Z63_DEBUG_FS_CHECK_CRC32 | FX_Z63_DEBUG_FS_CHECK_SHA256)))
        return FX_Z63_DEBUG_ARGUMENT;
    const char *raw_name = (const char *)(payload + 56);
    if (!fx_z63_debug_fs_valid_name(raw_name, name_len)) return FX_Z63_DEBUG_DENIED;
    for (uint32_t i = name_len; i < FX_Z63_DEBUG_FS_MAX_NAME; ++i) {
        if (raw_name[i] != 0) return FX_Z63_DEBUG_ARGUMENT;
    }
    char name[FX_Z63_DEBUG_FS_MAX_NAME];
    memcpy(name, raw_name, name_len);
    name[name_len] = 0;
    const uint32_t result = backend->fs_write_begin(backend->context, name, total);
    if (result != FX_Z63_DEBUG_OK) return result;
    uint32_t sid = state->next_fs_session + 1u;
    if (!sid) sid = 1u;
    state->next_fs_session = sid;
    fs_write_reset(state);
    state->fs_write.active = 1u;
    state->fs_write.session_id = sid;
    state->fs_write.check_mode = check_mode;
    state->fs_write.expected_crc32 = expected_crc;
    state->fs_write.total_bytes = total;
    memcpy(state->fs_write.expected_sha256, payload + 24, 32u);
    memcpy(state->fs_write.name, name, sizeof(name));
    state->fs_write.crc_state = UINT32_C(0xffffffff);
    FxSha256 sha;
    fx_sha256_init(&sha);
    fs_sha_save(&state->fs_write, &sha);
    put32(out, sid);
    put32(out + 4, FX_Z63_DEBUG_FS_CHUNK);
    put32(out + 8, 1u);
    put32(out + 12, 0u);
    *bytes = sizeof(FxZ63DebugFsSession);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_fs_write_chunk(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                      uint32_t session_id, uint64_t offset,
                                      const uint8_t *payload, uint32_t length,
                                      uint8_t *out, uint32_t *bytes) {
    if (!length || length > FX_Z63_DEBUG_FS_CHUNK) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!state->fs_write.active || session_id != state->fs_write.session_id)
        return FX_Z63_DEBUG_STALE;
    if (offset != state->fs_write.received) return FX_Z63_DEBUG_ARGUMENT;
    if (length > state->fs_write.total_bytes - state->fs_write.received)
        return FX_Z63_DEBUG_BOUNDS;
    if (!backend || !backend->fs_write_chunk) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t result = backend->fs_write_chunk(backend->context, state->fs_write.name,
                                                    payload, length);
    if (result != FX_Z63_DEBUG_OK) {
        if (backend->fs_write_abort)
            (void)backend->fs_write_abort(backend->context, state->fs_write.name);
        fs_write_reset(state);
        return result;
    }
    state->fs_write.crc_state = fx_z63_debug_crc32_update(state->fs_write.crc_state, payload, length);
    FxSha256 sha;
    fs_sha_load(&state->fs_write, &sha);
    (void)fx_sha256_update(&sha, payload, length);
    fs_sha_save(&state->fs_write, &sha);
    state->fs_write.received += length;
    put32(out, session_id);
    put32(out + 4, (uint32_t)state->fs_write.received);
    put32(out + 8, (uint32_t)(state->fs_write.received >> 32));
    put32(out + 12, fx_z63_debug_crc32_final(state->fs_write.crc_state));
    *bytes = sizeof(FxZ63DebugFsProgress);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_fs_write_commit(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                       uint32_t session_id, uint8_t *out, uint32_t *bytes) {
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!state->fs_write.active || session_id != state->fs_write.session_id)
        return FX_Z63_DEBUG_STALE;
    if (!backend || !backend->fs_write_commit) return FX_Z63_DEBUG_UNSUPPORTED;
    const uint32_t actual_crc = fx_z63_debug_crc32_final(state->fs_write.crc_state);
    FxSha256 sha;
    fs_sha_load(&state->fs_write, &sha);
    uint8_t actual_sha[32];
    fx_sha256_final(&sha, actual_sha);
    int ok = (state->fs_write.received == state->fs_write.total_bytes);
    if (ok && (state->fs_write.check_mode & FX_Z63_DEBUG_FS_CHECK_CRC32))
        ok = (actual_crc == state->fs_write.expected_crc32);
    if (ok && (state->fs_write.check_mode & FX_Z63_DEBUG_FS_CHECK_SHA256))
        ok = (memcmp(actual_sha, state->fs_write.expected_sha256, 32u) == 0);
    if (!ok) {
        if (backend->fs_write_abort)
            (void)backend->fs_write_abort(backend->context, state->fs_write.name);
        fs_write_reset(state);
        return FX_Z63_DEBUG_INTEGRITY;
    }
    FxZ63DebugFsStat st;
    memset(&st, 0, sizeof(st));
    st.size = state->fs_write.total_bytes;
    st.exists = 1u;
    st.crc32 = actual_crc;
    memcpy(st.sha256, actual_sha, 32u);
    const uint32_t result = backend->fs_write_commit(backend->context, state->fs_write.name, &st);
    if (result != FX_Z63_DEBUG_OK) {
        if (backend->fs_write_abort)
            (void)backend->fs_write_abort(backend->context, state->fs_write.name);
        fs_write_reset(state);
        return result;
    }
    st.size = state->fs_write.total_bytes;
    st.exists = 1u;
    st.crc32 = actual_crc;
    memcpy(st.sha256, actual_sha, 32u);
    fs_write_reset(state);
    put_fs_stat(out, &st);
    *bytes = sizeof(st);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "card file committed atomically");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_fs_write_abort(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                                      uint32_t session_id, uint8_t *out, uint32_t *bytes) {
    if (!state->fs_write.active || session_id != state->fs_write.session_id)
        return FX_Z63_DEBUG_STALE;
    if (backend && backend->fs_write_abort)
        (void)backend->fs_write_abort(backend->context, state->fs_write.name);
    fs_write_reset(state);
    put32(out, session_id);
    put32(out + 4, 0u);
    put32(out + 8, 0u);
    put32(out + 12, 1u);
    *bytes = sizeof(FxZ63DebugFsSession);
    fx_z63_debug_log(state, 1u, backend && backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "card write aborted; TMP removed");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_ui_tap(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                              uint32_t packed_xy, uint32_t action, uint8_t *out,
                              uint32_t *bytes) {
    const uint32_t norm_x = packed_xy & 0xffffu;
    const uint32_t norm_y = (packed_xy >> 16) & 0xffffu;
    if (norm_x > FX_Z63_DEBUG_UI_NORM_MAX || norm_y > FX_Z63_DEBUG_UI_NORM_MAX || action > 2u)
        return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->ui_tap) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugUiTap tap;
    memset(&tap, 0, sizeof(tap));
    tap.norm_x = norm_x;
    tap.norm_y = norm_y;
    tap.action = action;
    const uint32_t result = backend->ui_tap(backend->context, norm_x, norm_y, action, &tap);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, tap.norm_x);
    put32(out + 4, tap.norm_y);
    put32(out + 8, tap.action);
    put32(out + 12, tap.injected);
    put32(out + 16, tap.preimage_ok);
    *bytes = sizeof(tap);
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_ui_goto(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                               uint32_t page_id, uint8_t *out, uint32_t *bytes) {
    if (!page_id) return FX_Z63_DEBUG_ARGUMENT;
    if (!mutation_allowed(state)) return FX_Z63_DEBUG_NOT_READY;
    if (!backend || !backend->ui_goto) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugUiGoto res;
    memset(&res, 0, sizeof(res));
    res.page_id = page_id;
    const uint32_t result = backend->ui_goto(backend->context, page_id, &res);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, res.page_id);
    put32(out + 4, res.accepted);
    put32(out + 8, res.preimage_ok);
    put32(out + 12, res.reserved);
    *bytes = sizeof(res);
    fx_z63_debug_log(state, 1u, backend->time_ms ? backend->time_ms(backend->context) : 0u,
                     "ui goto dispatched");
    return FX_Z63_DEBUG_OK;
}

static uint32_t handle_ui_state(const FxZ63DebugBackend *backend, uint8_t *out,
                                uint32_t *bytes) {
    if (!backend || !backend->ui_state) return FX_Z63_DEBUG_UNSUPPORTED;
    FxZ63DebugUiState st;
    memset(&st, 0, sizeof(st));
    const uint32_t result = backend->ui_state(backend->context, &st);
    if (result != FX_Z63_DEBUG_OK) return result;
    put32(out, st.page_id);
    put32(out + 4, st.selected_row);
    put32(out + 8, st.rows);
    put32(out + 12, st.master_on);
    put32(out + 16, st.armed_mask);
    put32(out + 20, st.flags);
    put32(out + 24, st.preimage_ok);
    put32(out + 28, st.reserved);
    *bytes = sizeof(st);
    return FX_Z63_DEBUG_OK;
}

uint32_t fx_z63_debug_request(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                              const uint8_t *input, uint32_t input_bytes, uint8_t *output,
                              uint32_t capacity, uint32_t *output_bytes) {
    if (output_bytes) *output_bytes = 0u;
    if (!state || !input || !output || !output_bytes ||
        input_bytes < FX_Z63_DEBUG_HEADER ||
        capacity < FX_Z63_DEBUG_HEADER + FX_Z63_DEBUG_MAX_DATA)
        return FX_Z63_DEBUG_ARGUMENT;
    const uint32_t request_id = get32(input + 8);
    const uint32_t opcode = get16(input + 6);
    uint32_t status = FX_Z63_DEBUG_OK;
    uint32_t data_bytes = 0u;
    memset(output, 0, FX_Z63_DEBUG_HEADER);

    if (get32(input) != UINT32_C(0x47424446) ||
        get16(input + 4) != FX_Z63_DEBUG_PROTOCOL_VERSION || !request_id ||
        get32(input + 28) != 0u)
        status = FX_Z63_DEBUG_INTEGRITY;
    else {
        const uint32_t arg0 = get32(input + 12);
        const uint64_t address = get64(input + 16);
        const uint32_t arg1 = get32(input + 24);
        const uint32_t payload_bytes = input_bytes > FX_Z63_DEBUG_HEADER
                                           ? input_bytes - FX_Z63_DEBUG_HEADER
                                           : 0u;
        if (input_bytes > FX_Z63_DEBUG_HEADER + FX_Z63_DEBUG_MAX_REQ_PAYLOAD)
            status = FX_Z63_DEBUG_ARGUMENT;
        else if (opcode == FX_Z63_DEBUG_PROBE_WRITE) {
            if (payload_bytes != arg1 || !payload_bytes || payload_bytes > FX_Z63_DEBUG_MAX_PAYLOAD)
                status = FX_Z63_DEBUG_ARGUMENT;
        } else if (opcode == FX_Z63_DEBUG_FS_STAT || opcode == FX_Z63_DEBUG_FS_READ_CHUNK) {
            if (payload_bytes != arg1 || !payload_bytes || payload_bytes >= FX_Z63_DEBUG_FS_MAX_NAME)
                status = FX_Z63_DEBUG_ARGUMENT;
        } else if (opcode == FX_Z63_DEBUG_FS_WRITE_BEGIN) {
            if (payload_bytes != arg1 || payload_bytes != sizeof(FxZ63DebugFsBegin))
                status = FX_Z63_DEBUG_ARGUMENT;
        } else if (opcode == FX_Z63_DEBUG_FS_WRITE_CHUNK) {
            if (payload_bytes != arg1 || !payload_bytes || payload_bytes > FX_Z63_DEBUG_FS_CHUNK)
                status = FX_Z63_DEBUG_ARGUMENT;
        } else if (input_bytes != FX_Z63_DEBUG_HEADER) {
            status = FX_Z63_DEBUG_ARGUMENT;
        }
        uint8_t *data = output + FX_Z63_DEBUG_HEADER;
        if (status != FX_Z63_DEBUG_OK) {
            /* Keep the operation-specific response below. */
        } else switch (opcode) {
        case FX_Z63_DEBUG_STATUS:
            if (arg0 || address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else {
                fill_status(state, backend, data);
                data_bytes = sizeof(FxZ63DebugStatus);
            }
            break;
        case FX_Z63_DEBUG_REGISTERS:
            if (arg0 || address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_registers(backend, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_READ_MEMORY:
            if (arg0) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_memory(backend, address, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_MODULES:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_modules(backend, arg0, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_LOGS:
            if (arg0) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_logs(state, address, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_MENU:
            if (arg0 || address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_menu(backend, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_TRIGGER:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_trigger(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_WRITE_MEMORY:
            status = FX_Z63_DEBUG_DENIED;
            break;
        case FX_Z63_DEBUG_REMOTE_KEY:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_remote_key(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_REMOTE_TOGGLE:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_remote_toggle(state, backend, arg0, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_REMOTE_TEST:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_remote_test(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_CONFIG_GET:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_config(state, arg0, 0u, 0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_CONFIG_SET:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_config(state, arg0, arg1, 1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_PROBE_READ:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_probe(state, backend, arg0, arg1, 0, 0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_PROBE_WRITE:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_probe(state, backend, arg0, arg1, input + FX_Z63_DEBUG_HEADER,
                                       1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_GATE_GET:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_gate_get(backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_GATE_SET:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_gate_set(state, backend, arg0, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_DIAG_DUMP:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_diag_dump(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_DIAG_READ:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_diag_read(backend, arg0, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FLAG_CLEAR:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_flag_clear(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_STAT:
            if (arg0 || address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_fs_stat(backend, input + FX_Z63_DEBUG_HEADER, arg1,
                                         data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_READ_CHUNK:
            status = handle_fs_read_chunk(backend, arg0, address,
                                          input + FX_Z63_DEBUG_HEADER, arg1,
                                          data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_WRITE_BEGIN:
            if (arg0 || address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_fs_write_begin(state, backend, input + FX_Z63_DEBUG_HEADER,
                                                arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_WRITE_CHUNK:
            status = handle_fs_write_chunk(state, backend, arg0, address,
                                           input + FX_Z63_DEBUG_HEADER, arg1,
                                           data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_WRITE_COMMIT:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_fs_write_commit(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_FS_WRITE_ABORT:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_fs_write_abort(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_UI_TAP:
            if (address) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_ui_tap(state, backend, arg0, arg1, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_UI_GOTO:
            if (address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_ui_goto(state, backend, arg0, data, &data_bytes);
            break;
        case FX_Z63_DEBUG_UI_STATE:
            if (arg0 || address || arg1) status = FX_Z63_DEBUG_ARGUMENT;
            else status = handle_ui_state(backend, data, &data_bytes);
            break;
        default:
            status = FX_Z63_DEBUG_UNSUPPORTED;
            break;
        }
    }
    if (status != FX_Z63_DEBUG_OK) {
        data_bytes = 0u;
    } else if (data_bytes > FX_Z63_DEBUG_MAX_DATA) {
        status = FX_Z63_DEBUG_INTEGRITY;
        data_bytes = 0u;
    }
    memcpy(output, "FDBR", 4u);
    put16(output + 4, FX_Z63_DEBUG_PROTOCOL_VERSION);
    put16(output + 6, (uint16_t)opcode);
    put32(output + 8, request_id);
    put32(output + 12, status);
    put32(output + 16, data_bytes);
    put32(output + 20, 1u);
    put32(output + 24, state->trigger_completed);
    put32(output + 28, 0u);
    *output_bytes = FX_Z63_DEBUG_HEADER + data_bytes;
    return FX_Z63_DEBUG_OK;
}
