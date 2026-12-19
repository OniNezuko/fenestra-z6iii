#ifndef FENESTRA_Z63_DEBUG_BRIDGE_H
#define FENESTRA_Z63_DEBUG_BRIDGE_H
#include <stddef.h>
#include <stdint.h>

#define FX_Z63_DEBUG_BINDING "z63.debug.bridge"
#define FX_Z63_DEBUG_BINDING_VERSION 1u
#define FX_Z63_DEBUG_PROTOCOL_VERSION 2u
#define FX_Z63_DEBUG_HEADER 32u
#define FX_Z63_DEBUG_MAX_DATA 768u
#define FX_Z63_DEBUG_MAX_PAYLOAD 64u
#define FX_Z63_DEBUG_MEMORY_CHUNK 512u
#define FX_Z63_DEBUG_LOG_SLOTS 16u
#define FX_Z63_DEBUG_LOG_BYTES 48u
#define FX_Z63_DEBUG_LOG_RECORD 64u
#define FX_Z63_DEBUG_MODULE_PAGE 8u
#define FX_Z63_DEBUG_MODULE_RECORD 64u
#define FX_Z63_DEBUG_CONFIG_SLOTS 8u
#define FX_Z63_DEBUG_PROBE_BYTES 256u
#define FX_Z63_DEBUG_TEST_PAGE 24u
#define FX_Z63_DEBUG_FS_CHUNK 512u
#define FX_Z63_DEBUG_FS_MAX_NAME 48u
#define FX_Z63_DEBUG_FS_MAX_FILE_BYTES (16u * 1024u * 1024u)
#define FX_Z63_DEBUG_MAX_REQ_PAYLOAD FX_Z63_DEBUG_FS_CHUNK
#define FX_Z63_DEBUG_GATE_MASTER UINT32_MAX
#define FX_Z63_DEBUG_GATE_FLAG_ENABLE 1u
#define FX_Z63_DEBUG_GATE_FLAG_PERSIST 2u
#define FX_Z63_DEBUG_FLAG_CLEAR_BACKUP 1u
#define FX_Z63_DEBUG_FS_CHECK_CRC32 1u
#define FX_Z63_DEBUG_FS_CHECK_SHA256 2u
#define FX_Z63_DEBUG_UI_NORM_MAX 10000u
#define FX_Z63_DEBUG_UI_FLAG_MENU_INSTALLED (1u << 0)
#define FX_Z63_DEBUG_UI_FLAG_TAP_CONFIRMED (1u << 1)
#define FX_Z63_DEBUG_UI_FLAG_GOTO_CONFIRMED (1u << 2)
#define FX_Z63_DEBUG_UI_FLAG_KEY_CONFIRMED (1u << 3)
#define FX_Z63_DEBUG_RAM_BEGIN UINT64_C(0xa00000000)
#define FX_Z63_DEBUG_RAM_END UINT64_C(0xa40000000)

enum {
    FX_Z63_DEBUG_BIND_STATUS = 1u,
    FX_Z63_DEBUG_BIND_ENABLE,
    FX_Z63_DEBUG_BIND_DISABLE,
    FX_Z63_DEBUG_BIND_POLL,
    FX_Z63_DEBUG_BIND_ACK_TRIGGER,
};
typedef struct {
    uint32_t version, enable, attached, trigger_sequence;
    uint32_t trigger_action, completed_sequence, completed_result, reserved;
} FxZ63DebugBindingStatus;
_Static_assert(sizeof(FxZ63DebugBindingStatus) == 32u, "Z63 debug binding status ABI");
typedef struct {
    uint32_t sequence, result;
} FxZ63DebugTriggerAck;
_Static_assert(sizeof(FxZ63DebugTriggerAck) == 8u, "Z63 debug trigger acknowledgement ABI");

enum {
    FX_Z63_DEBUG_STATUS = 1u,
    FX_Z63_DEBUG_REGISTERS,
    FX_Z63_DEBUG_READ_MEMORY,
    FX_Z63_DEBUG_MODULES,
    FX_Z63_DEBUG_LOGS,
    FX_Z63_DEBUG_MENU,
    FX_Z63_DEBUG_TRIGGER,
    FX_Z63_DEBUG_WRITE_MEMORY = 9u,
    FX_Z63_DEBUG_REMOTE_KEY,
    FX_Z63_DEBUG_REMOTE_TOGGLE,
    FX_Z63_DEBUG_REMOTE_TEST,
    FX_Z63_DEBUG_CONFIG_GET,
    FX_Z63_DEBUG_CONFIG_SET,
    FX_Z63_DEBUG_PROBE_WRITE,
    FX_Z63_DEBUG_PROBE_READ,
    FX_Z63_DEBUG_GATE_GET,
    FX_Z63_DEBUG_GATE_SET,
    FX_Z63_DEBUG_DIAG_DUMP,
    FX_Z63_DEBUG_DIAG_READ,
    FX_Z63_DEBUG_FLAG_CLEAR,
    FX_Z63_DEBUG_FS_STAT,
    FX_Z63_DEBUG_FS_READ_CHUNK,
    FX_Z63_DEBUG_FS_WRITE_BEGIN,
    FX_Z63_DEBUG_FS_WRITE_CHUNK,
    FX_Z63_DEBUG_FS_WRITE_COMMIT,
    FX_Z63_DEBUG_FS_WRITE_ABORT,
    FX_Z63_DEBUG_UI_TAP,
    FX_Z63_DEBUG_UI_GOTO,
    FX_Z63_DEBUG_UI_STATE,
};
enum {
    FX_Z63_DEBUG_OK = 0u,
    FX_Z63_DEBUG_ARGUMENT,
    FX_Z63_DEBUG_BUSY,
    FX_Z63_DEBUG_UNSUPPORTED,
    FX_Z63_DEBUG_INTEGRITY,
    FX_Z63_DEBUG_DENIED,
    FX_Z63_DEBUG_BOUNDS,
    FX_Z63_DEBUG_STALE,
    FX_Z63_DEBUG_NOT_READY,
};
enum {
    FX_Z63_DEBUG_TRIGGER_SELFTEST = 1u,
    FX_Z63_DEBUG_TRIGGER_UI_REFRESH,
};
enum {
    FX_Z63_DEBUG_KEY_NONE = 0u,
    FX_Z63_DEBUG_KEY_UP,
    FX_Z63_DEBUG_KEY_DOWN,
    FX_Z63_DEBUG_KEY_LEFT,
    FX_Z63_DEBUG_KEY_RIGHT,
    FX_Z63_DEBUG_KEY_OK,
    FX_Z63_DEBUG_KEY_MENU,
    FX_Z63_DEBUG_KEY_BACK,
};
enum {
    FX_Z63_DEBUG_TEST_HEALTH = 1u,
    FX_Z63_DEBUG_TEST_ALL = UINT32_MAX,
};

typedef struct {
    char name[16];
    uint8_t digest[32];
    uint32_t phase, entered, ui_puts, bytes;
} FxZ63DebugModule;
_Static_assert(sizeof(FxZ63DebugModule) == FX_Z63_DEBUG_MODULE_RECORD,
               "Z63 debug module record ABI");
typedef struct {
    uint64_t page_identity, descriptor;
    uint32_t installed, rows, catalog, reserved;
} FxZ63DebugMenu;
_Static_assert(sizeof(FxZ63DebugMenu) == 32u, "Z63 debug menu record ABI");

typedef struct {
    uint32_t protocol, read_only, write_enabled, enabled;
    uint32_t attached, module_count, module_active, log_count;
    uint32_t log_dropped, trigger_sequence, completed_sequence, completed_result;
    uint32_t menu_ready, preimage_ok;
} FxZ63DebugStatus;
_Static_assert(sizeof(FxZ63DebugStatus) == 56u, "Z63 debug status ABI");
typedef struct {
    uint32_t code, mask, injected, reserved;
} FxZ63DebugRemoteKey;
_Static_assert(sizeof(FxZ63DebugRemoteKey) == 16u, "Z63 debug remote key ABI");
typedef struct {
    uint32_t index, enabled, applied, phase, entered, reserved;
} FxZ63DebugToggle;
_Static_assert(sizeof(FxZ63DebugToggle) == 24u, "Z63 debug toggle ABI");
typedef struct {
    uint32_t index, result, phase, entered, runtime_enabled, reserved;
} FxZ63DebugTestRecord;
_Static_assert(sizeof(FxZ63DebugTestRecord) == 24u, "Z63 debug test record ABI");
typedef struct {
    uint32_t key, value, flags, reserved;
} FxZ63DebugConfigRecord;
_Static_assert(sizeof(FxZ63DebugConfigRecord) == 16u, "Z63 debug config ABI");

typedef struct {
    uint32_t feature_id, master_on, armed, visible, persisted, reserved;
} FxZ63DebugGateRecord;
_Static_assert(sizeof(FxZ63DebugGateRecord) == 24u, "Z63 debug gate record ABI");

typedef struct {
    uint32_t total_bytes, crc32, dumped, reserved;
} FxZ63DebugDiagInfo;
_Static_assert(sizeof(FxZ63DebugDiagInfo) == 16u, "Z63 debug diag info ABI");

typedef struct {
    uint32_t offset, bytes, total_bytes, crc32;
} FxZ63DebugChunkHeader;
_Static_assert(sizeof(FxZ63DebugChunkHeader) == 16u, "Z63 debug chunk header ABI");

typedef struct {
    uint32_t existed, backed_up, cleared, reserved;
} FxZ63DebugFlagResult;
_Static_assert(sizeof(FxZ63DebugFlagResult) == 16u, "Z63 debug flag result ABI");

typedef struct {
    uint64_t size;
    uint32_t exists, flags, crc32, reserved;
    uint8_t sha256[32];
} FxZ63DebugFsStat;
_Static_assert(sizeof(FxZ63DebugFsStat) == 56u, "Z63 debug fs stat ABI");

typedef struct {
    uint64_t total_bytes;
    uint32_t crc32, check_mode, name_len, reserved;
    uint8_t sha256[32];
    char name[FX_Z63_DEBUG_FS_MAX_NAME];
} FxZ63DebugFsBegin;
_Static_assert(sizeof(FxZ63DebugFsBegin) == 104u, "Z63 debug fs begin ABI");

typedef struct {
    uint32_t session_id, max_chunk, active, reserved;
} FxZ63DebugFsSession;
_Static_assert(sizeof(FxZ63DebugFsSession) == 16u, "Z63 debug fs session ABI");

typedef struct {
    uint32_t session_id, received_lo, received_hi, crc32;
} FxZ63DebugFsProgress;
_Static_assert(sizeof(FxZ63DebugFsProgress) == 16u, "Z63 debug fs progress ABI");

typedef struct {
    uint32_t norm_x, norm_y, action, injected, preimage_ok;
} FxZ63DebugUiTap;
_Static_assert(sizeof(FxZ63DebugUiTap) == 20u, "Z63 debug ui tap ABI");

typedef struct {
    uint32_t page_id, accepted, preimage_ok, reserved;
} FxZ63DebugUiGoto;
_Static_assert(sizeof(FxZ63DebugUiGoto) == 16u, "Z63 debug ui goto ABI");

typedef struct {
    uint32_t page_id, selected_row, rows, master_on;
    uint32_t armed_mask, flags, preimage_ok, reserved;
} FxZ63DebugUiState;
_Static_assert(sizeof(FxZ63DebugUiState) == 32u, "Z63 debug ui state ABI");

typedef struct {
    uint32_t active, session_id, check_mode, expected_crc32;
    uint64_t total_bytes, received;
    uint8_t expected_sha256[32];
    char name[FX_Z63_DEBUG_FS_MAX_NAME];
    uint32_t crc_state;
    uint32_t sha_state[8];
    uint64_t sha_bytes;
    uint32_t sha_used;
    uint8_t sha_tail[64];
} FxZ63DebugFsWriteState;

typedef struct {
    uint32_t sequence, time_ms, level, bytes;
    char text[FX_Z63_DEBUG_LOG_BYTES];
} FxZ63DebugLog;
_Static_assert(sizeof(FxZ63DebugLog) == FX_Z63_DEBUG_LOG_RECORD,
               "Z63 debug log record ABI");
typedef struct {
    FxZ63DebugLog logs[FX_Z63_DEBUG_LOG_SLOTS];
    uint32_t log_head, log_count, log_dropped, next_log_sequence;
    uint32_t trigger_sequence, trigger_pending, trigger_action;
    uint32_t trigger_completed, trigger_result;
    uint32_t enabled, attached, preimage_ok, menu_ready;
    uint32_t config[FX_Z63_DEBUG_CONFIG_SLOTS];
    uint8_t probe[FX_Z63_DEBUG_PROBE_BYTES];
    uint32_t next_fs_session;
    FxZ63DebugFsWriteState fs_write;
} FxZ63DebugState;

typedef struct {
    void *context;
    uint32_t (*time_ms)(void *);
    uint32_t (*registers)(void *, uint64_t values[10]);
    uint32_t (*read_memory)(void *, uint64_t address, uint8_t *out, uint32_t bytes);
    uint32_t (*module_count)(void *);
    uint32_t (*module_get)(void *, uint32_t index, FxZ63DebugModule *out);
    uint32_t (*menu_get)(void *, FxZ63DebugMenu *out);
    uint32_t (*remote_key)(void *, uint32_t code, uint32_t *mask);
    uint32_t (*remote_toggle)(void *, uint32_t index, uint32_t enabled,
                              FxZ63DebugToggle *out);
    uint32_t (*remote_test)(void *, uint32_t index, FxZ63DebugTestRecord *out);
    uint32_t (*probe_allowed)(void *, uint32_t offset, uint32_t bytes, uint32_t write);
    uint32_t (*gate_get)(void *, uint32_t feature_id, FxZ63DebugGateRecord *out);
    uint32_t (*gate_set)(void *, uint32_t feature_id, uint32_t enable, uint32_t persist,
                         FxZ63DebugGateRecord *out);
    uint32_t (*diag_dump)(void *, uint32_t flags, FxZ63DebugDiagInfo *out);
    uint32_t (*diag_read)(void *, uint32_t offset, uint32_t length, uint8_t *out,
                          uint32_t *actual, uint32_t *total_bytes, uint32_t *crc32);
    uint32_t (*flag_clear)(void *, uint32_t flags, FxZ63DebugFlagResult *out);
    uint32_t (*fs_stat)(void *, const char *name, FxZ63DebugFsStat *out);
    uint32_t (*fs_read_chunk)(void *, const char *name, uint64_t offset, uint32_t length,
                              uint8_t *out, uint32_t *actual, uint64_t *total_bytes);
    uint32_t (*fs_write_begin)(void *, const char *name, uint64_t total_bytes);
    uint32_t (*fs_write_chunk)(void *, const char *name, const uint8_t *data, uint32_t bytes);
    uint32_t (*fs_write_commit)(void *, const char *name, FxZ63DebugFsStat *out);
    uint32_t (*fs_write_abort)(void *, const char *name);
    uint32_t (*ui_tap)(void *, uint32_t norm_x, uint32_t norm_y, uint32_t action,
                       FxZ63DebugUiTap *out);
    uint32_t (*ui_goto)(void *, uint32_t page_id, FxZ63DebugUiGoto *out);
    uint32_t (*ui_state)(void *, FxZ63DebugUiState *out);
} FxZ63DebugBackend;

void fx_z63_debug_init(FxZ63DebugState *);
void fx_z63_debug_log(FxZ63DebugState *, uint32_t level, uint32_t time_ms, const char *text);
void fx_z63_debug_binding_status(const FxZ63DebugState *, FxZ63DebugBindingStatus *);
uint32_t fx_z63_debug_queue_trigger(FxZ63DebugState *, uint32_t action);
uint32_t fx_z63_debug_ack_trigger(FxZ63DebugState *, uint32_t sequence, uint32_t result);
int fx_z63_debug_fs_valid_name(const char *name, uint32_t length);
uint32_t fx_z63_debug_crc32_update(uint32_t crc, const uint8_t *data, uint32_t bytes);
uint32_t fx_z63_debug_crc32_final(uint32_t crc);
uint32_t fx_z63_debug_request(FxZ63DebugState *, const FxZ63DebugBackend *, const uint8_t *input,
                              uint32_t input_bytes, uint8_t *output, uint32_t capacity,
                              uint32_t *output_bytes);
#endif
