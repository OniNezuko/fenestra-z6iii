#include "storage_paths.h"
#include "port.h"
#include "../../card_boot_native.h"
#include "card_boot_profile.h"
#include "fenestra_startup_files.h"
#include "fenestra_memory.h"
#include "module_api.h"

extern int fx_z63_menu_ui_up(void);

/* Present only in the ProRes-enabled Port build. */
extern void fx_z63_prores_service(FxZ63PortState *) __attribute__((weak));

/* One lifetime-covered Port tick: runs from the persistent settings worker for
 * the whole attach, independent of module workers. */
void fx_z63_startup_maintenance(FxZ63PortState *state) {
    if (state) atomic_fetch_add_explicit(&state->maintenance_ticks, 1u, memory_order_relaxed);
    /* The card worker can attach after APP_READY at a moment the menu system is
     * not up yet; neither place that sets "z63.ui.ready" runs again then, and
     * modules waiting for it give up (camera 2026-12-19: no module rows). */
    if (!fx_z63_ui_ready() && fx_z63_menu_ui_up()) fx_z63_ui_set_ready();
    fx_z63_residents_tick(state);
#ifdef FX_Z63_GCSV
    if (state) fx_z63_gyro_tick(state);
#endif
    if (fx_z63_prores_service) fx_z63_prores_service(state);
}

extern int fx_card_port_boot_aborted(void);
extern int fx_card_port_card_mounted(void);
extern int fx_card_port_attachment_ready(void);
extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);
extern uint32_t fx_z63_journal_native_write(int32_t, const void *, uint32_t, uint32_t *, void *);
extern uint32_t fx_z63_journal_native_remove(const char *);

#define INTERRUPTED UINT32_C(0x80000001)
#define FLAG_PATH FX_Z63_CONFIG_DIR "\\B_" FX_BOOT_FIRMWARE_TAG ".FLG"
#define CFG0_PATH FX_Z63_CONFIG_DIR "\\S_" FX_BOOT_FIRMWARE_TAG ".0"
#define CFG1_PATH FX_Z63_CONFIG_DIR "\\S_" FX_BOOT_FIRMWARE_TAG ".1"
#define JOURNAL_PATHS {FLAG_PATH, CFG0_PATH, CFG1_PATH}
static int ready(void) { return !fx_card_port_boot_aborted() && fx_card_port_card_mounted(); }

static int32_t open_record(const char *path, uint32_t flags, uint32_t attributes) {
    if (flags || attributes || !ready()) return (int32_t)INTERRUPTED;
    return fx_card_boot_open(0, path, FX_TEXT_READ);
}

static uint32_t read_record(int32_t fd, void *buffer, uint32_t bytes, uint32_t *actual) {
    if (!ready()) return INTERRUPTED;
    return fx_card_boot_read_native(0, fd, buffer, bytes, actual);
}

static uint32_t close_record(int32_t fd) { return fx_card_boot_close(0, fd); }

static uint32_t deny_write(int32_t fd, const void *bytes, uint32_t count, uint32_t *done, void *arg) {
    (void)fd; (void)bytes; (void)count; (void)arg;
    *done = 0u;
    return INTERRUPTED;
}

static uint32_t deny_remove(const char *path) { (void)path; return INTERRUPTED; }

static int32_t arm_open(const char *path,uint32_t flags,uint32_t attributes) {
    if (memcmp(path, FLAG_PATH, sizeof(FLAG_PATH)) || attributes || !fx_z63_port_can_start_workers())
        return (int32_t)INTERRUPTED;
    if (!flags) return open_record(path,0u,0u);
    return flags==0x101u ? fx_z63_journal_native_open(path,flags,0u) : (int32_t)INTERRUPTED;
}

static uint32_t arm_write(int32_t fd,const void *data,uint32_t bytes,uint32_t *done,void *arg) {
    if (!fx_z63_port_can_start_workers() || bytes!=FX_STARTUP_RECORD) return INTERRUPTED;
    return fx_z63_journal_native_write(fd,data,bytes,done,arg);
}

static int32_t cleanup_open(const char *path,uint32_t flags,uint32_t attributes) {
    if (flags || attributes || memcmp(path,FLAG_PATH,sizeof(FLAG_PATH)) || !fx_card_port_card_mounted())
        return (int32_t)INTERRUPTED;
    return fx_card_boot_open(0,path,FX_TEXT_READ);
}

static uint32_t cleanup_read(int32_t fd,void *data,uint32_t bytes,uint32_t *done) {
    return fx_card_port_card_mounted() ? fx_card_boot_read_native(0,fd,data,bytes,done) : INTERRUPTED;
}

static uint32_t cleanup_remove(const char *path) {
    if (memcmp(path,FLAG_PATH,sizeof(FLAG_PATH)) || !fx_card_port_card_mounted()) return INTERRUPTED;
    return fx_z63_journal_native_remove(path);
}

static uint32_t journal_status(const FxStartup *journal, FxResult result) {
    if (result == FX_CLOSE) return FX_Z63_JOURNAL_CLOSE;
    if (result == FX_INTEGRITY) return FX_Z63_JOURNAL_INVALID;
    if (result != FX_OK) return FX_Z63_JOURNAL_IO;
    if (journal->abnormal_flag) return FX_Z63_JOURNAL_ABNORMAL;
    return journal->desired & FX_STARTUP_AUTO ? FX_Z63_JOURNAL_ON : FX_Z63_JOURNAL_OFF;
}

FxResult fx_z63_startup_inspect(FxZ63PortState *state) {
    static const FxStartupFileProfile profile = {
        open_record, read_record, deny_write, close_record, deny_remove,
        JOURNAL_PATHS, UINT32_C(0x80000010),
    };
    const _Atomic uint32_t disabled = 0u;
    FxStartupFiles files = {.profile = &profile, .shutdown = &disabled, .cleanup_window = &disabled};
    FxStartupIO io;
    FxResult r = fx_startup_files(&io, &files);
    if (r != FX_OK) return r;
    fx_startup_init_profile(&state->startup, 0, 630201u);
    r = fx_startup_inspect(&state->startup, &io);
    if (r != FX_CLOSE && fx_card_port_boot_aborted()) return FX_INTERRUPTED;
    atomic_store_explicit(&state->journal_status, journal_status(&state->startup, r), memory_order_release);
    return r;
}

FxResult fx_z63_startup_arm(FxZ63PortState *state) {
    static const FxStartupFileProfile profile={arm_open,read_record,arm_write,close_record,deny_remove,
        JOURNAL_PATHS,UINT32_C(0x80000010)};
    if (state->startup.abnormal_flag || !(state->startup.desired&FX_STARTUP_AUTO) || !fx_z63_port_can_start_workers())
        return FX_STATE;
    const _Atomic uint32_t disabled=0u;
    FxStartupFiles files={.profile=&profile,.shutdown=&disabled,.cleanup_window=&disabled};
    FxStartupIO io;
    FxResult r=fx_startup_files(&io,&files);
    if (r!=FX_OK) return r;
    uint64_t token=fx_card_boot_clock_ms(0);
    return fx_startup_arm(&state->startup,&io,token?token:1u);
}

FxResult fx_z63_startup_clean_shutdown(FxZ63PortState *state) {
    static const FxStartupFileProfile profile={cleanup_open,cleanup_read,deny_write,close_record,cleanup_remove,
        JOURNAL_PATHS,UINT32_C(0x80000010)};
    const _Atomic uint32_t enabled=1u;
    FxStartupFiles files={.profile=&profile,.shutdown=&enabled,.cleanup_window=&enabled};
    FxStartupIO io;
    FxResult r=fx_startup_files(&io,&files);
    return r==FX_OK ? fx_startup_clean_shutdown(&state->startup,&io,1) : r;
}

static int settings_ready(void) {
    FxZ63PortState *state = fx_z63_port_state();
    return state && fx_card_port_attachment_ready() && ready() &&
        atomic_load_explicit(&state->settings, memory_order_acquire) == FX_Z63_SETTINGS_BUSY;
}

static int32_t settings_open(const char *path, uint32_t flags, uint32_t attributes) {
    if (attributes || !settings_ready()) return (int32_t)INTERRUPTED;
    if (!flags) return fx_card_boot_open(0, path, FX_TEXT_READ);
    if (flags != 0x101u || (memcmp(path, CFG0_PATH, sizeof(CFG0_PATH)) &&
                            memcmp(path, CFG1_PATH, sizeof(CFG1_PATH)))) return (int32_t)INTERRUPTED;
    return fx_z63_journal_native_open(path, flags, 0u);
}

static uint32_t settings_read(int32_t fd, void *data, uint32_t bytes, uint32_t *done) {
    return settings_ready() ? fx_card_boot_read_native(0, fd, data, bytes, done) : INTERRUPTED;
}

static uint32_t settings_write(int32_t fd, const void *data, uint32_t bytes, uint32_t *done, void *arg) {
    if (bytes != FX_STARTUP_RECORD || !settings_ready()) return INTERRUPTED;
    return fx_z63_journal_native_write(fd, data, bytes, done, arg);
}

static uint32_t settings_remove(const char *path) {
    return settings_ready() ? fx_z63_journal_native_remove(path) : INTERRUPTED;
}

static int settings_command_allowed(uint32_t status, uint32_t command) {
    if (command == FX_Z63_SETTINGS_RESET) return status == FX_Z63_JOURNAL_INVALID;
    return status == FX_Z63_JOURNAL_OFF ||
        status == FX_Z63_JOURNAL_ON || status == FX_Z63_JOURNAL_ABNORMAL ||
        status == FX_Z63_JOURNAL_NEXT_OFF || status == FX_Z63_JOURNAL_NEXT_ON;
}

static uint32_t save_settings(FxZ63PortState *state, uint32_t command) {
    static const FxStartupFileProfile profile = {
        settings_open, settings_read, settings_write, close_record, settings_remove,
        JOURNAL_PATHS, UINT32_C(0x80000010),
    };
    const _Atomic uint32_t disabled = 0u;
    FxStartupFiles files = {.profile = &profile, .shutdown = &disabled, .cleanup_window = &disabled};
    FxStartupIO io;
    FxResult result = fx_startup_files(&io, &files);
    if (result != FX_OK) return FX_Z63_JOURNAL_SAVE_ERROR;
    FxStartup journal;
    fx_startup_init_profile(&journal, 0, state->startup.record_identity);
    result = fx_startup_inspect(&journal, &io);
    uint32_t status = journal_status(&journal, result);
    if (!settings_command_allowed(status, command)) return status;
    if (state->startup.owned) {
        /* Settings must preserve the flag owned by this boot. */
        uint8_t record[FX_STARTUP_RECORD+1u];
        uint32_t bytes = 0u;
        result = io.read(io.context, FX_STARTUP_FLAG, record, sizeof(record), &bytes);
        if (result != FX_OK || bytes != FX_STARTUP_RECORD ||
            memcmp(record, state->startup.owned_record, FX_STARTUP_RECORD))
            return result == FX_CLOSE ? FX_Z63_JOURNAL_CLOSE : FX_Z63_JOURNAL_SAVE_ERROR;
        journal.owned = 1u;
        journal.desired = journal.persisted_desired;
        journal.abnormal_flag = 0u;
    }
    if (command == FX_Z63_SETTINGS_RESET) {
        if (state->startup.owned) return FX_Z63_JOURNAL_INVALID;
        result = fx_startup_reset(&journal, &io, FX_STARTUP_DEMO);
    } else {
        uint32_t desired = (journal.desired & ~FX_STARTUP_AUTO) |
            (command == FX_Z63_SETTINGS_NEXT_ON ? FX_STARTUP_AUTO : 0u);
        result = fx_startup_configure(&journal, &io, desired);
    }
    if (result == FX_CLOSE) return FX_Z63_JOURNAL_CLOSE;
    if (result != FX_OK) return FX_Z63_JOURNAL_SAVE_ERROR;
    if (journal.abnormal_flag) return FX_Z63_JOURNAL_ABNORMAL;
    if (command == FX_Z63_SETTINGS_RESET) return FX_Z63_JOURNAL_OFF;
    return journal.desired & FX_STARTUP_AUTO ? FX_Z63_JOURNAL_NEXT_ON : FX_Z63_JOURNAL_NEXT_OFF;
}

static void settings_worker(void *context) {
    FxZ63PortState *state = context;
#ifdef FX_Z63_GCSV
    fx_z63_gyro_enable(state);
#endif
    for (;;) {
        uint32_t command = atomic_load_explicit(&state->settings, memory_order_acquire);
        if (command & FX_Z63_SETTINGS_STOP) break;
        if (command == FX_Z63_SETTINGS_NEXT_ON || command == FX_Z63_SETTINGS_NEXT_OFF ||
            command == FX_Z63_SETTINGS_RESET) {
            uint32_t unlocked = 0u;
            if (atomic_compare_exchange_strong(&state->catalog_lock, &unlocked, 1u)) {
                if (atomic_compare_exchange_strong(&state->settings, &command, FX_Z63_SETTINGS_BUSY)) {
                    uint32_t status = atomic_load_explicit(&state->journal_status, memory_order_acquire);
                    if (settings_command_allowed(status, command)) {
                        status = save_settings(state, command);
                        atomic_store_explicit(&state->journal_status, status, memory_order_release);
                    }
                    uint32_t busy = FX_Z63_SETTINGS_BUSY;
                    if (!atomic_compare_exchange_strong(&state->settings, &busy, FX_Z63_SETTINGS_IDLE))
                        atomic_fetch_and_explicit(&state->settings, ~((uint32_t)FX_Z63_SETTINGS_BUSY), memory_order_release);
                }
                atomic_store_explicit(&state->catalog_lock, 0u, memory_order_release);
            }
        }
        if (atomic_load_explicit(&state->settings, memory_order_acquire) & FX_Z63_SETTINGS_STOP) break;
        fx_z63_startup_maintenance(state);
        if (fx_card_boot_wait_ms(0, 33u) != FX_OK) break;
    }
#ifdef FX_Z63_GCSV
    fx_z63_gyro_finish(state);
#endif
    atomic_fetch_or_explicit(&state->settings, FX_Z63_SETTINGS_STOP, memory_order_release);
}

void fx_z63_startup_settings_start(FxZ63PortState *state) {
    enum { SETTINGS_STACK = 16384u };
    uint32_t status = atomic_load_explicit(&state->journal_status, memory_order_acquire);
    uint32_t empty = 0u;
    if ((!settings_command_allowed(status, FX_Z63_SETTINGS_TOGGLE) &&
         !settings_command_allowed(status, FX_Z63_SETTINGS_RESET)) || !ready() ||
        !atomic_compare_exchange_strong(&state->settings, &empty, FX_Z63_SETTINGS_STARTING)) return;
    void *allocation = fx_card_boot_allocate(0, SETTINGS_STACK + 15u);
    if (allocation) {
        FxZ63NativeTask task = {.context = (uintptr_t)state, .entry = (uintptr_t)settings_worker, .priority = 33u,
            .stack_bytes = SETTINGS_STACK, .stack = ((uintptr_t)allocation + 15u) & ~(uintptr_t)15u,
            .processor = 1u, .affinity = UINT32_MAX};
        int32_t id = fx_z63_native_task_create(&task);
        if (id < 1) fx_card_boot_release(0, allocation);
        /* The RTOS can retain the stack after task creation. */
        if (id > 0 && ready() && fx_z63_native_task_resume(id) == 0) {
            uint32_t starting = FX_Z63_SETTINGS_STARTING;
            (void)atomic_compare_exchange_strong(&state->settings, &starting, FX_Z63_SETTINGS_IDLE);
            return;
        }
    }
    atomic_fetch_or_explicit(&state->settings, FX_Z63_SETTINGS_STOP, memory_order_release);
}

FxResult fx_z63_startup_settings_request(FxZ63PortState *state, uint32_t command) {
    if (!state || (command != FX_Z63_SETTINGS_TOGGLE && command != FX_Z63_SETTINGS_RESET) ||
        !fx_card_port_attachment_ready() || !ready())
        return FX_STATE;
    uint32_t status = atomic_load_explicit(&state->journal_status, memory_order_acquire);
    if (!settings_command_allowed(status, command)) return FX_STATE;
    if (command == FX_Z63_SETTINGS_TOGGLE)
        command = status == FX_Z63_JOURNAL_ON || status == FX_Z63_JOURNAL_NEXT_ON ?
            FX_Z63_SETTINGS_NEXT_OFF : FX_Z63_SETTINGS_NEXT_ON;
    uint32_t idle = FX_Z63_SETTINGS_IDLE;
    return atomic_compare_exchange_strong(&state->settings, &idle, command) ? FX_OK : FX_BUSY;
}
