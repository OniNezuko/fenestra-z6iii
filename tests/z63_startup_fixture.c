#define _CRT_SECURE_NO_WARNINGS
#include "port.h"
#include "r3d_ne.h"
#include "catalog.h"

int fx_z63_r3d_ne_state(void) { return FX_Z63_R3D_STOCK; }

void fx_z63_record_session_init(FxZ63RecordSession *record) {
    (void)record;
}

void fx_z63_nraw_init(FxZ63Nraw *nraw) {
    (void)nraw;
}
void fx_z63_ptp_init(FxPtp *ptp) { (void)ptp; }
void fx_z63_ptp_probe(FxZ63PortState *state) { (void)state; }
void fx_z63_debug_prepare(FxZ63PortState *state) { (void)state; }
void fx_z63_debug_shutdown(FxZ63PortState *state) { (void)state; }
void fx_z63_ai_init(FxZ63AiModels *state) { (void)state; }
void fx_z63_photo_tools_init(FxZ63PhotoTools *photo) { (void)photo; }
#include "card_boot_profile.h"
#include "fenestra_text.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Native resident hooks: this fixture's catalog has no native entries. */
FxResult fx_z63_catalog_start_resident(FxResident **out, const FxDiscoveredModule *entry,
                                       uint32_t owner, FxResidentHost host) {
    (void)out; (void)entry; (void)owner; (void)host; assert(0 && "no native entries"); return FX_STATE;
}
void fx_resident_request_stop(FxResident *r, uint32_t panic) { (void)r; (void)panic; assert(0 && "no residents"); }
FxResult fx_resident_poll(FxResident *r) { (void)r; return FX_OK; }
uint32_t fx_resident_phase(const FxResident *r) { (void)r; return FX_RESIDENT_STOPPED; }
FxResult fx_resident_error(const FxResident *r) { (void)r; return FX_OK; }
FxResult fx_card_boot_protect_rx(uintptr_t b, uint32_t rx, uint32_t rw) { (void)b; (void)rx; (void)rw; return FX_CAPABILITY; }
FxResult fx_card_boot_protect_data(uintptr_t b, uint32_t n, uint32_t w) { (void)b; (void)n; (void)w; return FX_CAPABILITY; }
FxPlatformOwner *fx_resident_owner(FxResident *r) { (void)r; return 0; }
void fx_platform_pulse(FxPlatformOwner *o, uint64_t t) { (void)o; (void)t; }
uint64_t fx_card_boot_translation(uintptr_t a, uint32_t w) { (void)a; (void)w; return 1u; }

static uint8_t records[3][FX_STARTUP_RECORD + 1u];
static uint32_t sizes[3], opens, closes, reads, menu_calls, cursor;
static int mounted, aborted, deny_open, fail_close, notify_ready, abort_read, current;
static FxZ63PortState *port;
static int guard,claimed,window,closing,confirmed,catalog,close_during_launch,shutdown_during_confirm,wrong_flag;
static uint32_t writes,removes,starts;
static void *settings_stack;
static FxZ63NativeTask settings_task;
static uint32_t settings_resumes,shutdown_waits,release_catalog_after;
static int shutdown_on_create,attached;
static const char *const paths[] = {
    "A:\\FENESTRA\\B_236BBD.FLG", "A:\\FENESTRA\\S_236BBD.0", "A:\\FENESTRA\\S_236BBD.1",
};
struct FxZ63ModuleWorker { uint32_t phase, entered; };
static FxZ63ModuleWorker mock_worker;
static void event(uint32_t id);

int fx_card_port_boot_aborted(void) { return aborted; }
int fx_card_port_card_mounted(void) { return mounted; }
int fx_card_port_attachment_ready(void) { return attached; }
void fx_card_port_notify_shutdown(void) { aborted = 1; }
void *fx_card_boot_allocate(void *ctx, uint32_t bytes) {
    (void)ctx;
    void *allocation = malloc(bytes);
    if (bytes == 16399u) settings_stack = allocation;
    return allocation;
}
void fx_card_boot_release(void *ctx, void *p) { (void)ctx; free(p); }
uint64_t fx_card_boot_clock_ms(void *ctx) { (void)ctx; return 1u; }
FxResult fx_card_boot_wait_ms(void *ctx,uint32_t n) {
    (void)ctx;
    if (aborted && ++shutdown_waits == release_catalog_after)
        atomic_store(&port->catalog_lock,0u);
    return n == 33u ? FX_INTERRUPTED : FX_OK;
}
int32_t fx_z63_native_task_create(const FxZ63NativeTask *task) {
    assert(task->context == (uintptr_t)port && task->entry && task->stack_bytes == 16384u);
    assert(settings_stack && task->stack >= (uintptr_t)settings_stack);
    settings_task = *task;
    return 3;
}
int32_t fx_z63_native_task_resume(int32_t task) {
    assert(task == 3 && settings_task.entry);
    ++settings_resumes;
    return 0;
}
uintptr_t fx_card_port_state_get(void) { return (uintptr_t)port; }
uintptr_t fx_card_port_state_publish(uintptr_t candidate) {
    if (!port) port = (FxZ63PortState *)candidate;
    return (uintptr_t)port;
}
void fx_z63_menu_install(FxZ63PortState *p) { assert(port && p == port); ++menu_calls; }
int fx_z63_data_service_guard_active(void) { return port && atomic_load(&port->nvm_guard_latched); }
int fx_card_port_can_start_workers(void) { return guard && window && claimed && !closing && !aborted; }
int fx_card_port_workers_confirmed(void) { return confirmed; }
int fx_card_port_workers_can_run(void) { return !aborted && (confirmed || fx_card_port_can_start_workers()); }
FxResult fx_card_port_claim_workers(void) {
    if(closing || aborted)return FX_INTERRUPTED;
    if(!guard)return FX_CAPABILITY;
    if(!window)return FX_STATE;
    if(claimed)return FX_BUSY;
    claimed=1;
    return FX_OK;
}
FxResult fx_card_port_close_start_window(void) {
    closing=1;
    return FX_OK;
}
FxResult fx_card_port_confirm_workers(void) {
    if(!fx_card_port_can_start_workers())return FX_INTERRUPTED;
    confirmed=1;
    if(shutdown_during_confirm)event(FX_BOOT_SHUTDOWN);
    return FX_OK;
}
FxResult fx_z63_catalog_collect(FxModuleInventory *inventory) {
    static FxDiscoveredModule entry={.id="sample",.file="sample.wlm",.entry_abi=FX_MODULE_ENTRY_SERVICES};
    if(catalog){inventory->count=1u;inventory->entries=&entry;}
    return FX_OK;
}
void fx_modules_destroy(FxModuleInventory *inventory) { inventory->count=0u; }
FxResult fx_z63_worker_start(const FxDiscoveredModule *entry,uint32_t owner,uint32_t generation,FxZ63ModuleWorker **out) {
    assert(fx_z63_data_service_guard_active() && fx_card_port_can_start_workers() && sizes[0]==FX_STARTUP_RECORD);
    assert(!strcmp(entry->id,"sample") && owner==1u && generation==1u && !*out);
    ++starts;
    mock_worker=(FxZ63ModuleWorker){FX_Z63_WORKER_ACTIVE,1u};
    *out=&mock_worker;
    if(close_during_launch)closing=1;
    return FX_OK;
}
void fx_z63_worker_request_stop(FxZ63ModuleWorker *w) { assert(w==&mock_worker); w->phase=FX_Z63_WORKER_STOPPED; }
uint32_t fx_z63_worker_phase(const FxZ63ModuleWorker *w) { return w->phase; }
int fx_z63_worker_entered(const FxZ63ModuleWorker *w) { return w->entered!=0u; }
uint64_t fx_z63_bootstrap_dispatch(void *message, uint32_t sync) { assert(message); return 42u + sync; }

static void event(uint32_t id) {
    uint32_t message[9] = {0};
    message[8] = id;
    assert(fx_z63_card_port_dispatch(message, 1u) == 43u);
}

static void run_settings(void) {
    assert(settings_resumes == 1u);
    ((void (*)(void *))settings_task.entry)((void *)settings_task.context);
}

static FxResult attach(void) {
    FxResult result = fx_z63_card_port_attach();
    if (result == FX_OK) attached = 1;
    return result;
}

static int path_id(const char *path) {
    for (int i = 0; i < 3; ++i) if (!strcmp(path, paths[i])) return i;
    assert(0);
    return -1;
}

int32_t fx_card_boot_open(void *ctx, const char *path, uint32_t mode) {
    (void)ctx;
    assert(mode == FX_TEXT_READ && mounted && current < 0 && (!aborted || confirmed));
    ++opens;
    if (notify_ready) { notify_ready = 0; event(FX_BOOT_APP_READY); }
    if (deny_open) return (int32_t)UINT32_C(0x80001003);
    int i = path_id(path);
    if (!sizes[i]) return (int32_t)UINT32_C(0x80000010);
    cursor = 0;
    current = i;
    return i;
}

uint32_t fx_card_boot_read_native(void *ctx, int32_t fd, void *buffer, uint32_t bytes, uint32_t *actual) {
    (void)ctx;
    assert((!aborted || confirmed) && bytes && fd == current && cursor <= sizes[fd]);
    *actual = sizes[fd] - cursor;
    if (*actual > 17u) *actual = 17u;
    if (*actual > bytes) *actual = bytes;
    memcpy(buffer, records[fd] + cursor, *actual);
    cursor += *actual;
    ++reads;
    if (abort_read) event(FX_BOOT_SHUTDOWN);
    return 0u;
}

uint32_t fx_card_boot_close(void *ctx, int32_t fd) {
    (void)ctx;
    assert(current == fd);
    current = -1;
    ++closes;
    return (uint32_t)fail_close;
}

int32_t fx_z63_journal_native_open(const char *path,uint32_t flags,uint32_t attributes) {
    int id = path_id(path);
    assert(flags==0x101u && !attributes && !sizes[id] && current<0 && !aborted && mounted);
    assert(id ? atomic_load(&port->settings)==FX_Z63_SETTINGS_BUSY : guard && fx_card_port_can_start_workers());
    ++opens;current=id;
    if (shutdown_on_create) event(FX_BOOT_SHUTDOWN);
    return id;
}
uint32_t fx_z63_journal_native_write(int32_t fd,const void *data,uint32_t bytes,uint32_t *done,void *arg) {
    assert(fd==current && !arg && bytes==FX_STARTUP_RECORD && !aborted);
    assert(fd ? atomic_load(&port->settings)==FX_Z63_SETTINGS_BUSY : guard);
    ++writes;
    memcpy(records[fd],data,bytes);
    if(wrong_flag && !fd)records[fd][0]^=1u;
    sizes[fd]=bytes;
    *done=bytes;
    return 0u;
}
uint32_t fx_z63_journal_native_remove(const char *path) {
    int id = path_id(path);
    if (aborted) assert(!id && confirmed && mock_worker.phase==FX_Z63_WORKER_STOPPED);
    else assert(atomic_load(&port->settings)==FX_Z63_SETTINGS_BUSY);
    ++removes;sizes[id]=0u;
    return 0u;
}

static void reset(void) {
    if(port)free(port->workers);
    free(port);
    free(settings_stack);
    settings_stack = 0;
    settings_task = (FxZ63NativeTask){0};
    port = 0;
    current = -1;
    mounted = 1;
    aborted = deny_open = fail_close = notify_ready = abort_read = 0;
    opens = closes = reads = menu_calls = 0u;
    guard=claimed=window=closing=confirmed=catalog=close_during_launch=shutdown_during_confirm=wrong_flag=0;
    writes=removes=starts=0u;
    settings_resumes=shutdown_waits=0u;
    shutdown_on_create=attached=0;
    memset(sizes, 0, sizeof(sizes));
}

static uint32_t status(void) { assert(port); return atomic_load_explicit(&port->journal_status, memory_order_acquire); }

int main(int argc, char **argv) {
    assert(argc == 3);
    for (int i = 1; i <= 2; ++i) {
        FILE *in = fopen(argv[i], "rb");
        assert(in && fread(records[i], 1u, FX_STARTUP_RECORD, in) == FX_STARTUP_RECORD && fgetc(in) == EOF);
        assert(fclose(in) == 0);
    }
    uint8_t on_cfg[FX_STARTUP_RECORD];
    memcpy(on_cfg,records[2],sizeof(on_cfg));
    reset();
    mounted = 0;
    assert(fx_z63_card_port_attach() == FX_TIMEOUT && !port && opens == 0u);
    mounted = 1;
    notify_ready = 1;
    assert(fx_z63_card_port_attach() == FX_OK && status() == FX_Z63_JOURNAL_OFF);
    assert(opens == 3u && reads == 0u && menu_calls == 1u);

    reset();
    sizes[1] = sizes[2] = FX_STARTUP_RECORD;
    event(FX_BOOT_APP_READY);
    FxZ63PortState *initial = port;
    assert(initial && status() == FX_Z63_JOURNAL_UNCHECKED);
    assert(fx_z63_card_port_attach() == FX_OK && port == initial && status() == FX_Z63_JOURNAL_ON);
    assert(port->startup.slot == 1u && closes == 2u && reads == 10u);

    reset();
    records[0][0] = 'x';
    sizes[0] = 1u;
    sizes[2] = FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach() == FX_OK && status() == FX_Z63_JOURNAL_ABNORMAL);
    assert(!(port->startup.desired & FX_STARTUP_AUTO) && opens == 3u && closes == 2u);

    reset();
    sizes[2] = FX_STARTUP_RECORD + 1u;
    assert(fx_z63_card_port_attach() == FX_OK && status() == FX_Z63_JOURNAL_INVALID);
    event(FX_BOOT_APP_READY);
    assert(menu_calls == 1u);

    reset();
    deny_open = 1;
    assert(fx_z63_card_port_attach() == FX_OK && status() == FX_Z63_JOURNAL_IO);
    assert(opens == 1u && closes == 0u);

    reset();
    sizes[0] = 1u;
    fail_close = 1;
    assert(fx_z63_card_port_attach() == FX_OK && status() == FX_Z63_JOURNAL_CLOSE);
    assert(opens == 1u && closes == 1u);

    reset();
    sizes[0] = 1u;
    abort_read = 1;
    assert(fx_z63_card_port_attach() == FX_INTERRUPTED && status() == FX_Z63_JOURNAL_UNCHECKED);
    assert(opens == 1u && reads == 1u && closes == 1u);
    event(FX_BOOT_APP_READY);
    assert(menu_calls == 0u);

    reset();window=catalog=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && !claimed && !writes && !starts);

    reset();guard=window=catalog=closing=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && !claimed && !writes && !starts);

    reset();guard=window=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && claimed && closing && !writes && !starts && !confirmed);

    reset();guard=window=catalog=wrong_flag=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && writes==1u && !starts && !confirmed);
    event(FX_BOOT_SHUTDOWN);
    assert(!removes && sizes[0]==FX_STARTUP_RECORD);

    reset();guard=window=catalog=close_during_launch=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && writes==1u && starts==1u && !confirmed);
    event(FX_BOOT_SHUTDOWN);
    assert(!removes && sizes[0]==FX_STARTUP_RECORD);

    reset();guard=window=catalog=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_OK && writes==1u && starts==1u && confirmed);
    assert(fx_card_port_close_start_window()==FX_OK && claimed && confirmed && closing);
    closing=1;
    assert(!fx_z63_port_can_start_workers() && fx_z63_port_admits_modules());
    event(FX_BOOT_SHUTDOWN);
    assert(!fx_z63_port_admits_modules() && removes==1u && !sizes[0]);
    assert(fx_z63_data_service_guard_active());

    reset();guard=window=catalog=1;sizes[2]=FX_STARTUP_RECORD;
    assert(attach()==FX_OK && confirmed);
    atomic_store(&port->catalog_lock,1u);
    release_catalog_after=2u;
    event(FX_BOOT_SHUTDOWN);
    assert(shutdown_waits==2u && removes==1u && !sizes[0]);
    release_catalog_after=0u;

    reset();guard=window=catalog=1;sizes[2]=FX_STARTUP_RECORD;
    assert(attach()==FX_OK && confirmed);
    atomic_store(&port->catalog_lock,1u);
    event(FX_BOOT_SHUTDOWN);
    assert(shutdown_waits==100u && !removes && sizes[0]==FX_STARTUP_RECORD);

    reset();guard=window=catalog=shutdown_during_confirm=1;sizes[2]=FX_STARTUP_RECORD;
    assert(fx_z63_card_port_attach()==FX_INTERRUPTED && confirmed);
    assert(removes==1u && !sizes[0]);
    event(FX_BOOT_SHUTDOWN);
    assert(removes==1u);

    reset();
    event(FX_BOOT_APP_READY);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_STATE);
    assert(fx_z63_card_port_attach()==FX_OK && status()==FX_Z63_JOURNAL_OFF && settings_resumes==1u);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_STATE);
    attached=1;
    guard=window=catalog=1;
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_BUSY);
    assert(!writes && !starts);
    run_settings();
    assert(status()==FX_Z63_JOURNAL_NEXT_ON && writes==1u && !starts && !sizes[0]);

    reset();guard=window=catalog=1;sizes[1]=FX_STARTUP_RECORD;
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_ON && starts==1u && confirmed);
    uint8_t current_flag[FX_STARTUP_RECORD];
    memcpy(current_flag,records[0],sizeof(current_flag));
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    run_settings();
    assert(status()==FX_Z63_JOURNAL_NEXT_OFF && writes==2u && !removes && sizes[2]==FX_STARTUP_RECORD);
    assert(!memcmp(current_flag,records[0],sizeof(current_flag)));
    event(FX_BOOT_SHUTDOWN);
    assert(removes==1u && !sizes[0]);
    reset();guard=window=catalog=1;sizes[1]=sizes[2]=FX_STARTUP_RECORD;
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_OFF && !starts);

    reset();
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_OFF);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    memcpy(records[2],on_cfg,sizeof(on_cfg));
    sizes[2]=FX_STARTUP_RECORD;
    run_settings();
    assert(status()==FX_Z63_JOURNAL_NEXT_ON && !writes && !removes);

    reset();sizes[1]=FX_STARTUP_RECORD + 1u;
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_INVALID);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_STATE);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_RESET)==FX_OK);
    run_settings();
    assert(status()==FX_Z63_JOURNAL_OFF && removes==1u && writes==1u && sizes[1]==FX_STARTUP_RECORD);

    reset();sizes[0]=1u;sizes[1]=FX_STARTUP_RECORD + 1u;
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_INVALID);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_RESET)==FX_OK);
    run_settings();
    assert(status()==FX_Z63_JOURNAL_ABNORMAL && removes==1u && writes==1u && sizes[0]==1u);

    reset();sizes[1]=FX_STARTUP_RECORD;
    assert(attach()==FX_OK && status()==FX_Z63_JOURNAL_OFF);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_RESET)==FX_STATE);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    fail_close=1;
    run_settings();
    assert(status()==FX_Z63_JOURNAL_CLOSE && !writes && !removes);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_STATE);

    reset();
    assert(attach()==FX_OK);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    shutdown_on_create=1;
    run_settings();
    assert(aborted && shutdown_waits==100u && !writes && !removes && closes==1u && current<0);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_STATE);
    reset();
    assert(attach()==FX_OK);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    event(FX_BOOT_SHUTDOWN);
    run_settings();
    assert(!writes && !removes && !closes);

    reset();
    assert(attach()==FX_OK && opens==3u);
    assert(fx_z63_startup_settings_request(port,FX_Z63_SETTINGS_TOGGLE)==FX_OK);
    mounted=0;
    run_settings();
    assert(status()==FX_Z63_JOURNAL_IO && opens==3u && !writes && !removes && !closes);
    reset();
    return 0;
}
