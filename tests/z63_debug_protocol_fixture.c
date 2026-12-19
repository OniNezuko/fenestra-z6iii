#include "z63_debug_bridge.h"
#include "fenestra_memory.h"
#include "fenestra_sha256.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
    uint32_t reads, memory, modules, menus, time;
    uint8_t memory_pattern;
    uint32_t keys, toggles, tests, probes;
    uint32_t gate_master, gate_armed, gate_persisted;
    uint32_t flag_exists, flag_backed_up, flag_cleared;
    uint8_t diag_buf[128];
    uint32_t diag_len;
    uint8_t tmp_buf[1024];
    uint32_t tmp_len, tmp_active, tmp_aborts, tmp_commits;
    uint8_t fs_buf[1024];
    uint32_t fs_len;
    uint32_t ui_page;
} Fake;

static uint32_t fake_time(void *context) {
    Fake *f = context;
    return ++f->time;
}
static uint32_t fake_registers(void *context, uint64_t values[10]) {
    (void)context;
    for (uint32_t i = 0; i < 10; ++i) values[i] = UINT64_C(0x1000) + i;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_memory(void *context, uint64_t address, uint8_t *out, uint32_t bytes) {
    Fake *f = context;
    ++f->memory;
    for (uint32_t i = 0; i < bytes; ++i)
        out[i] = (uint8_t)(f->memory_pattern + (address & 0xffu) + i);
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_module_count(void *context) {
    (void)context;
    return 3u;
}
static uint32_t fake_module_get(void *context, uint32_t index, FxZ63DebugModule *out) {
    Fake *f = context;
    ++f->modules;
    if (index >= 3u) return FX_Z63_DEBUG_BOUNDS;
    memset(out, 0, sizeof(*out));
    out->name[0] = (char)('a' + index);
    out->digest[0] = (uint8_t)(0x40 + index);
    out->phase = index == 1u ? 1u : 2u;
    out->entered = index + 1u;
    out->ui_puts = index + 5u;
    out->bytes = 100u + index;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_menu(void *context, FxZ63DebugMenu *out) {
    Fake *f = context;
    ++f->menus;
    out->installed = 1u;
    out->rows = 51u;
    out->catalog = 2u;
    out->page_identity = UINT64_C(0x0002000070000000);
    out->descriptor = UINT64_C(0xa1001234);
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_key(void *context, uint32_t code, uint32_t *mask) {
    Fake *f = context;
    ++f->keys;
    if (code != FX_Z63_DEBUG_KEY_OK) return FX_Z63_DEBUG_ARGUMENT;
    *mask = UINT32_C(1) << 16;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_toggle(void *context, uint32_t index, uint32_t enabled,
                            FxZ63DebugToggle *out) {
    Fake *f = context;
    ++f->toggles;
    memset(out, 0, sizeof(*out));
    out->index = index;
    out->enabled = enabled;
    out->applied = 1u;
    out->phase = 1u;
    out->entered = 1u;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_test(void *context, uint32_t index, FxZ63DebugTestRecord *out) {
    Fake *f = context;
    ++f->tests;
    memset(out, 0, sizeof(*out));
    out->index = index;
    out->result = index == 2u ? FX_Z63_DEBUG_NOT_READY : FX_Z63_DEBUG_OK;
    out->phase = 1u;
    out->entered = 1u;
    out->runtime_enabled = 1u;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_probe(void *context, uint32_t offset, uint32_t bytes, uint32_t write) {
    Fake *f = context;
    (void)write;
    ++f->probes;
    return offset <= 256u && bytes <= 256u - offset ? FX_Z63_DEBUG_OK
                                                     : FX_Z63_DEBUG_DENIED;
}
static uint32_t fake_gate_get(void *context, uint32_t fid, FxZ63DebugGateRecord *out) {
    Fake *f = context;
    out->feature_id = fid;
    out->master_on = f->gate_master;
    out->armed = f->gate_armed;
    out->visible = f->gate_armed;
    out->persisted = f->gate_persisted;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_gate_set(void *context, uint32_t fid, uint32_t enable, uint32_t persist,
                              FxZ63DebugGateRecord *out) {
    Fake *f = context;
    if (fid == FX_Z63_DEBUG_GATE_MASTER) f->gate_master = enable;
    else f->gate_armed = enable;
    if (persist) f->gate_persisted = 1u;
    return fake_gate_get(context, fid, out);
}
static uint32_t fake_diag_dump(void *context, uint32_t flags, FxZ63DebugDiagInfo *out) {
    Fake *f = context;
    (void)flags;
    static const char msg[] = "FENESTRA_DIAG v1\n";
    f->diag_len = (uint32_t)(sizeof(msg) - 1u);
    memcpy(f->diag_buf, msg, f->diag_len);
    out->total_bytes = f->diag_len;
    out->crc32 = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff), f->diag_buf, f->diag_len));
    out->dumped = 1u;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_diag_read(void *context, uint32_t offset, uint32_t length, uint8_t *out,
                               uint32_t *actual, uint32_t *total_bytes, uint32_t *crc32) {
    Fake *f = context;
    *total_bytes = f->diag_len;
    *crc32 = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff), f->diag_buf, f->diag_len));
    if (offset >= f->diag_len) { *actual = 0u; return FX_Z63_DEBUG_OK; }
    uint32_t take = f->diag_len - offset;
    if (take > length) take = length;
    memcpy(out, f->diag_buf + offset, take);
    *actual = take;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_flag_clear(void *context, uint32_t flags, FxZ63DebugFlagResult *out) {
    Fake *f = context;
    out->existed = f->flag_exists;
    if (f->flag_exists) {
        if (flags & FX_Z63_DEBUG_FLAG_CLEAR_BACKUP) {
            out->backed_up = 1u;
            f->flag_backed_up = 1u;
        }
        f->flag_exists = 0u;
        f->flag_cleared = 1u;
        out->cleared = 1u;
    }
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_stat(void *context, const char *name, FxZ63DebugFsStat *out) {
    Fake *f = context;
    (void)name;
    out->size = f->fs_len;
    out->exists = f->fs_len ? 1u : 0u;
    out->crc32 = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff), f->fs_buf, f->fs_len));
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_read_chunk(void *context, const char *name, uint64_t offset,
                                   uint32_t length, uint8_t *out, uint32_t *actual,
                                   uint64_t *total_bytes) {
    Fake *f = context;
    (void)name;
    *total_bytes = f->fs_len;
    if (offset >= f->fs_len) { *actual = 0u; return FX_Z63_DEBUG_OK; }
    uint32_t take = f->fs_len - (uint32_t)offset;
    if (take > length) take = length;
    memcpy(out, f->fs_buf + offset, take);
    *actual = take;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_write_begin(void *context, const char *name, uint64_t total_bytes) {
    Fake *f = context;
    (void)name;
    if (total_bytes > sizeof(f->tmp_buf)) return FX_Z63_DEBUG_BOUNDS;
    f->tmp_active = 1u;
    f->tmp_len = 0u;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_write_chunk(void *context, const char *name, const uint8_t *data,
                                    uint32_t bytes) {
    Fake *f = context;
    (void)name;
    if (!f->tmp_active || f->tmp_len + bytes > sizeof(f->tmp_buf)) return FX_Z63_DEBUG_BOUNDS;
    memcpy(f->tmp_buf + f->tmp_len, data, bytes);
    f->tmp_len += bytes;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_write_commit(void *context, const char *name, FxZ63DebugFsStat *out) {
    Fake *f = context;
    (void)name;
    (void)out;
    memcpy(f->fs_buf, f->tmp_buf, f->tmp_len);
    f->fs_len = f->tmp_len;
    f->tmp_active = 0u;
    f->tmp_len = 0u;
    ++f->tmp_commits;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_fs_write_abort(void *context, const char *name) {
    Fake *f = context;
    (void)name;
    f->tmp_active = 0u;
    f->tmp_len = 0u;
    ++f->tmp_aborts;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_ui_tap(void *context, uint32_t x, uint32_t y, uint32_t action,
                            FxZ63DebugUiTap *out) {
    (void)context; (void)x; (void)y; (void)action; (void)out;
    return FX_Z63_DEBUG_UNSUPPORTED;
}
static uint32_t fake_ui_goto(void *context, uint32_t page_id, FxZ63DebugUiGoto *out) {
    Fake *f = context;
    if (page_id != 690u && page_id != 0x7000u) return FX_Z63_DEBUG_DENIED;
    f->ui_page = page_id;
    out->page_id = page_id;
    out->accepted = 1u;
    out->preimage_ok = 1u;
    return FX_Z63_DEBUG_OK;
}
static uint32_t fake_ui_state(void *context, FxZ63DebugUiState *out) {
    Fake *f = context;
    out->page_id = f->ui_page;
    out->rows = 51u;
    out->master_on = f->gate_master;
    out->flags = FX_Z63_DEBUG_UI_FLAG_MENU_INSTALLED | FX_Z63_DEBUG_UI_FLAG_GOTO_CONFIRMED |
                 FX_Z63_DEBUG_UI_FLAG_KEY_CONFIRMED;
    out->preimage_ok = 1u;
    return FX_Z63_DEBUG_OK;
}

static uint32_t r16(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}
static uint32_t r32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
           (uint32_t)p[3] << 24;
}
static void put32(uint8_t *p, uint32_t v) {
    for (uint32_t i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (i * 8u));
}
static void request(uint8_t raw[32], uint16_t op, uint32_t id, uint32_t arg0,
                    uint64_t address, uint32_t arg1) {
    memset(raw, 0, 32);
    memcpy(raw, "FDBG", 4);
    raw[4] = 2;
    raw[6] = (uint8_t)op;
    raw[7] = (uint8_t)(op >> 8);
    put32(raw + 8, id);
    put32(raw + 12, arg0);
    put32(raw + 16, (uint32_t)address);
    put32(raw + 20, (uint32_t)(address >> 32));
    put32(raw + 24, arg1);
}
static uint32_t send(FxZ63DebugState *state, const FxZ63DebugBackend *backend,
                     const uint8_t *req, uint32_t req_bytes, uint8_t *reply, uint32_t *bytes) {
    uint8_t copy[600];
    assert(req_bytes <= sizeof(copy));
    memcpy(copy, req, req_bytes);
    return fx_z63_debug_request(state, backend, copy, req_bytes, reply, 801u, bytes);
}
static uint32_t status_of(const uint8_t *reply) { return r32(reply + 12); }

int main(void) {
    FxZ63DebugState state;
    fx_z63_debug_init(&state);
    Fake fake = {.memory_pattern = 0x30, .gate_master = 1u, .flag_exists = 1u, .ui_page = 690u};
    const FxZ63DebugBackend backend = {
        &fake, fake_time, fake_registers, fake_memory,
        fake_module_count, fake_module_get, fake_menu,
        fake_key, fake_toggle, fake_test, fake_probe,
        fake_gate_get, fake_gate_set, fake_diag_dump, fake_diag_read, fake_flag_clear,
        fake_fs_stat, fake_fs_read_chunk,
        fake_fs_write_begin, fake_fs_write_chunk, fake_fs_write_commit, fake_fs_write_abort,
        fake_ui_tap, fake_ui_goto, fake_ui_state,
    };
    uint8_t req[600], reply[801];
    uint32_t bytes = 0;

    request(req, FX_Z63_DEBUG_STATUS, 1, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(bytes == 32 + 56 && status_of(reply) == FX_Z63_DEBUG_OK);
    assert(memcmp(reply, "FDBR", 4) == 0 && r16(reply + 4) == 2 && r32(reply + 8) == 1);
    assert(r32(reply + 20) == 1u && r32(reply + 16) == 56u);
    assert(r32(reply + 32 + 4) == 0u && r32(reply + 32 + 8) == 0u);
    assert(r32(reply + 32 + 20) == 3u && r32(reply + 32 + 24) == 1u);

    request(req, FX_Z63_DEBUG_REGISTERS, 2, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 80u);
    assert(r32(reply + 32) == 0x1000 && r32(reply + 32 + 72) == 0x1009);

    request(req, FX_Z63_DEBUG_READ_MEMORY, 3, 0, UINT64_C(0xa00010002), 16);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 16u && fake.memory == 1u);
    assert(reply[32] == (uint8_t)(0x30 + 2));
    request(req, FX_Z63_DEBUG_READ_MEMORY, 4, 0, UINT64_C(0x40160000), 16);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_DENIED && fake.memory == 1u);
    request(req, FX_Z63_DEBUG_READ_MEMORY, 5, 0, UINT64_C(0xa3fffff0), 32);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_DENIED && fake.memory == 1u);
    request(req, FX_Z63_DEBUG_READ_MEMORY, 6, 0, UINT64_C(0xa00000000), 513);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT && fake.memory == 1u);

    request(req, FX_Z63_DEBUG_WRITE_MEMORY, 7, 0, UINT64_C(0xa00000000), 4);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_DENIED && r32(reply + 16) == 0u);
    assert(fake.memory == 1u);

    request(req, FX_Z63_DEBUG_MODULES, 8, 0, 0, 2);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 8u + 128u);
    assert(r32(reply + 32) == 3u && r32(reply + 36) == 2u);
    assert(reply[40] == 'a' && reply[40 + 64] == 'b');
    assert(reply[40 + 48] == 2u && reply[40 + 64 + 48] == 1u);
    request(req, FX_Z63_DEBUG_MODULES, 9, 2, 0, 2);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(r32(reply + 36) == 1u && reply[40] == 'c');
    request(req, FX_Z63_DEBUG_MODULES, 10, 0, 0, 9);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT);

    for (uint32_t i = 0; i < 20; ++i) {
        char text[8] = {'l', 'o', 'g', (char)('0' + i), 0};
        fx_z63_debug_log(&state, i & 3u, i, text);
    }
    assert(state.log_count == 16u && state.log_dropped == 4u);
    request(req, FX_Z63_DEBUG_LOGS, 11, 0, 0, 4);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 44) == 4u);
    uint32_t after = r32(reply + 32);
    assert(after == 8u && r32(reply + 48) == 5u);
    assert(reply[64] == 'l' && reply[67] == '4');
    request(req, FX_Z63_DEBUG_LOGS, 12, 0, after, 8);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(r32(reply + 44) == 8u && r32(reply + 32) == 16u);

    request(req, FX_Z63_DEBUG_MENU, 13, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 32u);
    assert(r32(reply + 32) == 1u && r32(reply + 36) == 51u);
    assert(r32(reply + 40) == 2u && r32(reply + 48) == 0x70000000u);

    request(req, FX_Z63_DEBUG_TRIGGER, 14, FX_Z63_DEBUG_TRIGGER_SELFTEST, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_NOT_READY);
    state.attached = state.enabled = state.preimage_ok = 1u;
    request(req, FX_Z63_DEBUG_STATUS, 15, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(r32(reply + 32 + 4) == 0u && r32(reply + 32 + 8) == 1u);
    request(req, FX_Z63_DEBUG_REMOTE_KEY, 20, FX_Z63_DEBUG_KEY_OK, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 16u && fake.keys == 1u);
    assert(r32(reply + 32 + 4) == 0x10000u && r32(reply + 32 + 8) == 1u);
    request(req, FX_Z63_DEBUG_REMOTE_KEY, 21, 99u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT && fake.keys == 1u);
    request(req, FX_Z63_DEBUG_REMOTE_TOGGLE, 22, 1u, 0, 0u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 24u && fake.toggles == 1u);
    assert(r32(reply + 32) == 1u && r32(reply + 36) == 0u && r32(reply + 40) == 1u);
    request(req, FX_Z63_DEBUG_REMOTE_TOGGLE, 23, 3u, 0, 1u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_BOUNDS);
    request(req, FX_Z63_DEBUG_REMOTE_TEST, 24, 2u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 16u + 24u);
    assert(r32(reply + 32) == 1u && r32(reply + 36) == 0u && r32(reply + 40) == 1u);
    assert(r32(reply + 48 + 4) == FX_Z63_DEBUG_NOT_READY);
    request(req, FX_Z63_DEBUG_REMOTE_TEST, 25, FX_Z63_DEBUG_TEST_ALL, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 36) == 2u && r32(reply + 40) == 1u);
    request(req, FX_Z63_DEBUG_CONFIG_SET, 26, 3u, 0, 0x12345678u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 32) == 3u && r32(reply + 36) == 0x12345678u);
    request(req, FX_Z63_DEBUG_CONFIG_GET, 27, 3u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(r32(reply + 36) == 0x12345678u && r32(reply + 40) == 3u);
    request(req, FX_Z63_DEBUG_PROBE_WRITE, 28, 8u, 0, 4u);
    req[32] = 0xaa; req[33] = 0xbb; req[34] = 0xcc; req[35] = 0xdd;
    assert(send(&state, &backend, req, 36, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && fake.probes == 1u && state.probe[8] == 0xaau);
    request(req, FX_Z63_DEBUG_PROBE_READ, 29, 8u, 0, 4u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 16) == 4u && reply[32] == 0xaau);
    request(req, FX_Z63_DEBUG_PROBE_WRITE, 30, 254u, 0, 4u);
    req[32] = 1; req[33] = 2; req[34] = 3; req[35] = 4;
    assert(send(&state, &backend, req, 36, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT && fake.probes == 2u);
    request(req, FX_Z63_DEBUG_CONFIG_SET, 31, 0u, 0, 1u);
    state.enabled = 0u;
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_NOT_READY);
    state.enabled = 1u;
    request(req, FX_Z63_DEBUG_TRIGGER, 14, FX_Z63_DEBUG_TRIGGER_SELFTEST, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == 0 && r32(reply + 32) == 1u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_BUSY);
    assert(fx_z63_debug_ack_trigger(&state, 2u, 0u) == FX_Z63_DEBUG_STALE);
    assert(fx_z63_debug_ack_trigger(&state, 1u, 0u) == FX_Z63_DEBUG_OK);
    request(req, FX_Z63_DEBUG_STATUS, 15, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(r32(reply + 32 + 40) == 1u && r32(reply + 32 + 44) == 0u);

    request(req, FX_Z63_DEBUG_STATUS, 16, 0, 0, 0);
    req[0] = 0;
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_INTEGRITY);
    request(req, FX_Z63_DEBUG_STATUS, 17, 0, 0, 0);
    assert(send(&state, &backend, req, 33, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT);
    request(req, FX_Z63_DEBUG_STATUS, 18, 0, 0, 0);
    put32(req + 28, 1u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_INTEGRITY);
    request(req, 99u, 19, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_UNSUPPORTED);

    /* Path validation allowlist & traversal guards */
    assert(fx_z63_debug_fs_valid_name("GATE.CFG", 8u) == 1);
    assert(fx_z63_debug_fs_valid_name("mod.wlm", 7u) == 1);
    assert(fx_z63_debug_fs_valid_name("DIAG.TXT", 8u) == 1);
    assert(fx_z63_debug_fs_valid_name("S_236BBD.0", 10u) == 1);
    assert(fx_z63_debug_fs_valid_name("meta.json", 9u) == 1);
    assert(fx_z63_debug_fs_valid_name("../GATE.CFG", 11u) == 0);
    assert(fx_z63_debug_fs_valid_name("A:\\GATE.CFG", 11u) == 0);
    assert(fx_z63_debug_fs_valid_name("sub/a.CFG", 9u) == 0);
    assert(fx_z63_debug_fs_valid_name("B_236BBD.FLG", 12u) == 0);
    assert(fx_z63_debug_fs_valid_name("a.TMP", 5u) == 0);
    assert(fx_z63_debug_fs_valid_name("a.BAK", 5u) == 0);
    assert(fx_z63_debug_fs_valid_name("a.exe", 5u) == 0);
    assert(fx_z63_debug_fs_valid_name(".CFG", 4u) == 0);
    assert(fx_z63_debug_fs_valid_name("noext", 5u) == 0);

    /* Gate get/set */
    request(req, FX_Z63_DEBUG_GATE_SET, 40, 2u, 0,
            FX_Z63_DEBUG_GATE_FLAG_ENABLE | FX_Z63_DEBUG_GATE_FLAG_PERSIST);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 40) == 1u && r32(reply + 48) == 1u);
    request(req, FX_Z63_DEBUG_GATE_GET, 41, 2u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 40) == 1u);

    /* Diag dump/read & flag clear with backup */
    request(req, FX_Z63_DEBUG_DIAG_DUMP, 42, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 40) == 1u);
    request(req, FX_Z63_DEBUG_DIAG_READ, 43, 0, 0, 64u);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 36) == fake.diag_len);
    request(req, FX_Z63_DEBUG_FLAG_CLEAR, 44, FX_Z63_DEBUG_FLAG_CLEAR_BACKUP, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 32) == 1u &&
           r32(reply + 36) == 1u && r32(reply + 40) == 1u);

    /* FS write multi-chunk + SHA256/CRC32 commit */
    static const uint8_t payload[] = "hello-fenestra-card-payload";
    const uint32_t plen = (uint32_t)(sizeof(payload) - 1u);
    const uint32_t pcrc = fx_z63_debug_crc32_final(
        fx_z63_debug_crc32_update(UINT32_C(0xffffffff), payload, plen));
    FxSha256 psha;
    uint8_t pdigest[32];
    fx_sha256_init(&psha);
    assert(fx_sha256_update(&psha, payload, plen) == FX_OK);
    fx_sha256_final(&psha, pdigest);
    request(req, FX_Z63_DEBUG_FS_WRITE_BEGIN, 45, 0, 0, sizeof(FxZ63DebugFsBegin));
    memset(req + 32, 0, sizeof(FxZ63DebugFsBegin));
    put32(req + 32, plen);
    put32(req + 32 + 8, pcrc);
    put32(req + 32 + 12, FX_Z63_DEBUG_FS_CHECK_CRC32 | FX_Z63_DEBUG_FS_CHECK_SHA256);
    put32(req + 32 + 16, 8u);
    memcpy(req + 32 + 24, pdigest, 32u);
    memcpy(req + 32 + 56, "TEST.CFG", 8u);
    assert(send(&state, &backend, req, 32 + sizeof(FxZ63DebugFsBegin), reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK);
    uint32_t sid = r32(reply + 32);
    request(req, FX_Z63_DEBUG_FS_WRITE_CHUNK, 46, sid, 0, 10u);
    memcpy(req + 32, payload, 10u);
    assert(send(&state, &backend, req, 42u, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK);
    request(req, FX_Z63_DEBUG_FS_WRITE_CHUNK, 47, sid, 10u, plen - 10u);
    memcpy(req + 32, payload + 10u, plen - 10u);
    assert(send(&state, &backend, req, 32u + plen - 10u, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK);
    request(req, FX_Z63_DEBUG_FS_WRITE_COMMIT, 48, sid, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && fake.tmp_commits == 1u && fake.fs_len == plen);

    /* Corrupt digest must fail integrity and auto-abort TMP */
    request(req, FX_Z63_DEBUG_FS_WRITE_BEGIN, 49, 0, 0, sizeof(FxZ63DebugFsBegin));
    memset(req + 32, 0, sizeof(FxZ63DebugFsBegin));
    put32(req + 32, plen);
    put32(req + 32 + 8, pcrc ^ 1u);
    put32(req + 32 + 12, FX_Z63_DEBUG_FS_CHECK_CRC32);
    put32(req + 32 + 16, 8u);
    memcpy(req + 32 + 56, "TEST.CFG", 8u);
    assert(send(&state, &backend, req, 32 + sizeof(FxZ63DebugFsBegin), reply, &bytes) == FX_Z63_DEBUG_OK);
    sid = r32(reply + 32);
    request(req, FX_Z63_DEBUG_FS_WRITE_CHUNK, 50, sid, 0, plen);
    memcpy(req + 32, payload, plen);
    assert(send(&state, &backend, req, 32u + plen, reply, &bytes) == FX_Z63_DEBUG_OK);
    request(req, FX_Z63_DEBUG_FS_WRITE_COMMIT, 51, sid, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_INTEGRITY && fake.tmp_aborts == 1u && fake.tmp_active == 0u);

    /* UI gates: tap unconfirmed fails closed, goto allowlist, ui_state readback */
    request(req, FX_Z63_DEBUG_UI_TAP, 52, (5000u << 16) | 5000u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_UNSUPPORTED);
    request(req, FX_Z63_DEBUG_UI_TAP, 53, (10001u << 16) | 5000u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_ARGUMENT);
    request(req, FX_Z63_DEBUG_UI_GOTO, 54, 0x7000u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && fake.ui_page == 0x7000u);
    request(req, FX_Z63_DEBUG_UI_GOTO, 55, 0x9999u, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_DENIED);
    request(req, FX_Z63_DEBUG_UI_STATE, 56, 0, 0, 0);
    assert(send(&state, &backend, req, 32, reply, &bytes) == FX_Z63_DEBUG_OK);
    assert(status_of(reply) == FX_Z63_DEBUG_OK && r32(reply + 32) == 0x7000u);

    printf("Z63_DEBUG_PROTOCOL_OK\n");
    return 0;
}
