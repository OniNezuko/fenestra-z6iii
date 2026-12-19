/* Card Port lifecycle and stock Setup integration. */
#include "../../card_boot_native.h"
#include "card_boot_profile.h"
#include "port.h"
#include "fenestra_gate.h"
#include "ptp.h"
#include "debug_bridge.h"
#include "prores.h"
#include "prores_writer_routes.h"
#include "r3d_ne.h"
#include "fenestra_hooks.h"
#include "module_api.h"
#include "theme_builtin.h"
#include "cleanup_builtin.h"
#include "video_orient.h"
#include "guide_builtin.h"
#include "psmerge_builtin.h"
#include "fenestra_memory.h"
#include "fenestra_module_bus.h"
#include "fenestra_native_apps.h"
#include "fenestra_native_display.h"
#include "fenestra_native_linux.h"
#include "fenestra_native_mapping.h"
#include "fenestra_native_ptp.h"
#include "fenestra_native_rtos.h"
#include "fenestra_native_ui_dispatch.h"
#include "fenestra_platform_native.h"

extern int fx_card_port_boot_aborted(void);
extern int fx_card_port_card_mounted(void);
extern void fx_card_port_notify_shutdown(void);
extern FxResult fx_card_port_close_start_window(void);
extern uint64_t fx_z63_bootstrap_dispatch(void *, uint32_t);
extern uintptr_t fx_card_port_state_get(void);
extern uintptr_t fx_card_port_state_publish(uintptr_t);

FxZ63PortState *fx_z63_port_state(void) { return (FxZ63PortState *)fx_card_port_state_get(); }

static FxZ63PortState *ensure_state(void) {
    FxZ63PortState *state = fx_z63_port_state();
    if (state) return state;
    state = fx_card_boot_allocate(0, (uint32_t)sizeof(*state));
    if (!state) return 0;
    memset(state, 0, sizeof(*state));
    fx_z63_record_session_init(&state->record);
    fx_z63_nraw_init(&state->nraw);
    fx_z63_ptp_init(&state->ptp);
    fx_z63_debug_prepare(state);
    fx_z63_item51_init(&state->item51);
    fx_z63_pc_ring_init(&state->precapture);
    fx_z63_wav_shutter_init(&state->wav_shutter);
    fx_z63_ai_init(&state->ai);
    fx_z63_pixel_shift_init(&state->pixel_shift);
    fx_z63_photo_tools_init(&state->photo);
    FxZ63PortState *published = (FxZ63PortState *)fx_card_port_state_publish((uintptr_t)state);
    if (published != state) fx_card_boot_release(0, state);
    return published;
}

FxResult fx_z63_card_port_attach(void) {
    if (fx_card_port_boot_aborted()) return FX_INTERRUPTED;
    if (!fx_card_port_card_mounted()) return FX_TIMEOUT;
    FxZ63PortState *state = ensure_state();
    if (!state) return FX_BUDGET;
#if defined(__aarch64__)
    /* Boot Fenestra gate (first boot defaults ON -> auto-enables MiSans ZH_CN.HIF
     * as fid 2; saved OFF keeps stock font). APP_READY retries if early FS fails. */
    (void)fx_z63_fenestra_gate_boot(state);
    (void)fx_z63_assets_font_boot(state);
    /* Before modules start. Each built-in stays off while its old module
     * (PLUGINS\shutter.wlm, theme.wlm, vorient.wlm) is on the card. */
    fx_z63_wav_shutter_prepare(state);
    fx_z63_theme_prepare(state);
    fx_z63_cleanup_prepare(state);
    fx_z63_video_orient_prepare(state);
    fx_z63_guide_prepare(state);
    fx_z63_psmerge_prepare(state);
#endif
    fx_z63_ptp_probe(state);
    /* The Loader already runs on a card worker. Keep Setup available if the
     * startup journal is corrupt or unreadable. */
    if (fx_z63_startup_inspect(state) == FX_OK)
        fx_z63_startup_activate(state);
    if (fx_card_port_boot_aborted()) return FX_INTERRUPTED;
    if (!fx_card_port_card_mounted()) return FX_TIMEOUT;
    fx_z63_startup_settings_start(state);
    /* Read-only: record whether the native R3D NE sites are stock or foreign. */
    atomic_store_explicit(&state->r3d_state, (uint32_t)fx_z63_r3d_ne_state(),
                          memory_order_release);
#if FX_Z63_PRO_RES_WRITER
    /* Availability is the stock NCTG preimage; the pointer itself is only
     * swapped while a lease has selected ProRes. */
    fx_z63_prores_writer_probe(state);
#endif
    /* The card worker usually attaches after APP_READY has passed: the fonts
     * above are in place and the menus install on first open (the install
     * accepts layout headers a theme module has replaced), so native modules
     * may change UI tables from here on. If APP_READY is still to come, its
     * dispatch below sets the flag after the menu install. */
    if (fx_z63_menu_ui_up())
        fx_z63_ui_set_ready();
    /* Last: may wait up to 10 s for the audio pool. */
    fx_z63_wav_shutter_boot(state);
    return FX_OK;
}

uint64_t fx_z63_card_port_dispatch(void *message, uint32_t synchronous) {
    uint32_t event = message ? *(const uint32_t *)((const uint8_t *)message + 32u) : UINT32_MAX;
    if (event == FX_BOOT_SHUTDOWN) {
        fx_z63_debug_shutdown(fx_z63_port_state());
        #if FX_Z63_PRO_RES_WRITER
        fx_z63_prores_writer_restore(fx_z63_port_state());
        #endif
        fx_card_port_notify_shutdown();
        fx_z63_startup_stop(fx_z63_port_state());
    }
    uint64_t result = fx_z63_bootstrap_dispatch(message, synchronous);
    if (event == FX_BOOT_APP_READY && !fx_card_port_boot_aborted()) {
        FxZ63PortState *state = ensure_state();
        if (state) {
#if defined(__aarch64__)
            (void)fx_z63_fenestra_gate_boot(state);
            (void)fx_z63_assets_font_boot(state);
#endif
            fx_z63_menu_install(state);
            /* Native modules may now change UI tables (after the Port's own
             * menu install has checked the stock descriptors). */
            fx_z63_ui_set_ready();
        }
    }
    return result;
}

const FxNativeDisplayProfile fx_native_display_profile = {
    .ram_begin = UINT64_C(0xa00000000), .ram_end = UINT64_C(0xa40000000),
};
const FxNativeLinuxProfile fx_native_linux_profile = {0};
const FxNativeRtosProfile fx_native_rtos_profile = {0};
const FxNativeUiDispatchProfile fx_native_ui_dispatch_profile = {0};

FxHookRegistry *fx_native_hooks(void) { return 0; }
FxNativeApps *fx_native_apps_domain(void) { return 0; }
FxNativeMappingRegistry *fx_native_mappings(void) { return 0; }
FxModuleBus *fx_native_module_bus(void) { return 0; }
FxNativeUiDispatch *fx_native_ui_dispatch_domain(void) { return 0; }
uint32_t fx_native_module_loaded(const char *id) { (void)id; return 0u; }
FxResult fx_native_apps_flush_native(void) { return FX_CAPABILITY; }
FxResult fx_native_ui_flush_owner(FxPlatformOwner *owner) { (void)owner; return FX_CAPABILITY; }
void fx_native_module_fault(FxPlatformOwner *owner, FxResult error) {
    if (!owner) return;
    uint32_t first = 0u;
    uint32_t result = error == FX_OK ? FX_INTEGRITY : (uint32_t)error;
    (void)atomic_compare_exchange_strong(&owner->first_error, &first, result);
    atomic_store_explicit(&owner->phase, FX_OWNER_FAULT, memory_order_release);
}
