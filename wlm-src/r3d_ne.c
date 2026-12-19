/* Interactive R3D NE switch with explicit ON/CLEAR and card restore. */
#include "fenestra_sdk.h"
#include "b_interactive.h"

#define R3D_BINDING "camera.video.r3d_ne"
#define R3D_CONFIG "A:/DCIM/100NCZ63/b_r3d.cfg"
#define R3D_MAGIC 0x52334431u

enum { R3D_STATUS = 0u, R3D_SET = 1u, R3D_CLEAR = 2u };
typedef struct {
    uint32_t expected_revision, enabled, mode_selector, flags;
} R3DSet;
_Static_assert(sizeof(R3DSet) == 16u, "camera.video.r3d_ne SET ABI");

enum {
    PH_START, PH_OPEN_WAIT, PH_STATUS_WAIT, PH_CFG_LOAD_WAIT, PH_ACTION_WAIT,
    PH_CFG_SAVE_WAIT, PH_UI, PH_POLL
};
enum { STATUS_BOOT, STATUS_CONFIG_VERIFY, STATUS_USER_VERIFY, STATUS_REFRESH };

static FxSdkClient client;
static BInteractiveUi ui;
static BCardConfig config;
static uint64_t binding;
static uint32_t phase, status_job, retries;
static int ui_ready;
static volatile uint32_t revision, state, enabled, mode_id, last_status, flags;
static volatile uint32_t target_enabled, reload, changed, last_result;

static int submit_status(const FxServiceModule *api, uint32_t job) {
    status_job = job;
    phase = PH_STATUS_WAIT;
    return b_status(&client, api, binding) == FX_OK ? 0 : -1;
}

static int submit_enabled(const FxServiceModule *api, uint32_t value,
                          uint32_t config_apply) {
    target_enabled = value;
    reload = config_apply;
    retries = 0u;
    phase = PH_ACTION_WAIT;
    if (!value)
        return b_call(&client, api, binding, R3D_CLEAR, 0, 0u) == FX_OK ? 0 : -1;
    if (!mode_id || mode_id == 0xffffffffu) return -1;
    R3DSet set = {revision, 1u, mode_id, 0u};
    return b_call(&client, api, binding, R3D_SET, &set, sizeof(set)) == FX_OK ? 0 : -1;
}

static int begin_ui(const FxServiceModule *api, int refresh) {
    if (b_ui_begin(&ui, &client, api, refresh) != 0) return -1;
    phase = PH_UI;
    return 0;
}

static int begin_status_ui(const FxServiceModule *api) {
    ui.option_value = enabled ? 1u : 0u;
    if (enabled) b_ui_status_2u(&ui, "R3D 开 模式 ", mode_id, " 版本 ", revision);
    else b_ui_copy(ui.status_text, "R3D NE 关");
    return begin_ui(api, ui_ready);
}

static int process_ui_event(const FxServiceModule *api, const FxUiEvent *event) {
    if (event->control == B_UI_OPTION_ID && event->event == FX_INPUT_CHANGE) {
        if (event->value > 1u) return begin_status_ui(api);
        if (event->value == (enabled ? 1u : 0u)) {
            ui.option_value = enabled;
            return begin_status_ui(api);
        }
        if (event->value && (!mode_id || mode_id == 0xffffffffu)) {
            b_ui_copy(ui.status_text, "R3D NE 模式不可用");
            return begin_ui(api, 1);
        }
        return submit_enabled(api, event->value, 0u);
    }
    if (event->control == B_UI_ACTION_ID && event->event == FX_INPUT_ACTIVATE)
        return submit_status(api, STATUS_REFRESH);
    return begin_ui(api, 1);
}

int fenestra_module_entry(const FxModuleServices *base) {
    const FxServiceModule *api = 0;
    int checked = b_client_check(base, &api);
    if (checked) return checked;
    const uint32_t required = FX_SDK_QUERY | FX_SDK_MENU |
                              FX_SDK_BINDING | FX_SDK_FILES;
    if ((api->capabilities & required) != required) return FX_CAPABILITY;

    /* A hidden provider can deny OPEN. Leave the cached request idle until retry. */
    static uint64_t retry_at;
    if (api->time_ms < retry_at) return 0;
    if (client.pending) {
        FxServiceReply reply;
        int taken = b_take(&client, api, &reply);
        if (!taken) return 0;
        if (taken < 0) return 3;
        last_result = reply.result;

        if (phase == PH_OPEN_WAIT) {
            if (reply.result == FX_CAPABILITY && !reply.value[0]) {
                retry_at = api->time_ms + 5000u;
                phase = PH_START;
                return 0;
            }
            if (reply.result != FX_OK || !reply.value[0]) return reply.result == FX_OK ? 4 : (int)reply.result;
            binding = reply.value[0];
            return submit_status(api, STATUS_BOOT);
        }
        if (phase == PH_STATUS_WAIT) {
            if (reply.result != FX_OK || reply.bytes < 24u) {
                b_ui_copy(ui.status_text, "R3D NE 状态不可用");
                return begin_ui(api, ui_ready);
            }
            revision = b_u32(reply.data + 0u);
            state = b_u32(reply.data + 4u);
            enabled = b_u32(reply.data + 8u);
            mode_id = b_u32(reply.data + 12u);
            last_status = b_u32(reply.data + 16u);
            flags = b_u32(reply.data + 20u);
            if (status_job == STATUS_BOOT) {
                ui.option_value = enabled ? 1u : 0u;
                if (enabled) b_ui_status_2u(&ui, "R3D 开 模式 ", mode_id, " 版本 ", revision);
                else b_ui_copy(ui.status_text, "R3D NE 关");
                phase = PH_CFG_LOAD_WAIT;
                if (b_cfg_start_load(&config, &client, api, R3D_CONFIG,
                                     R3D_MAGIC) != FX_OK) return 5;
                return 0;
            }
            if (status_job == STATUS_REFRESH) {
                b_ui_copy(ui.status_text, "状态已刷新");
                return begin_status_ui(api);
            }
            if (status_job == STATUS_CONFIG_VERIFY) {
                changed = (enabled ? 1u : 0u) == target_enabled ? 1u : 0u;
                b_ui_copy(ui.status_text, changed ? "已恢复保存的 R3D NE" :
                                                  "保存的 R3D NE 未生效");
                return begin_status_ui(api);
            }
            changed = (enabled ? 1u : 0u) == target_enabled ? 1u : 0u;
            if (!changed) {
                b_ui_copy(ui.status_text, "R3D NE 操作未生效");
                return begin_status_ui(api);
            }
            b_ui_copy(ui.status_text, "R3D NE 已应用，保存中");
            phase = PH_CFG_SAVE_WAIT;
            if (b_cfg_start_save(&config, &client, api, target_enabled, 0u) != FX_OK) {
                b_ui_copy(ui.status_text, "已应用，无法保存");
                return begin_status_ui(api);
            }
            return 0;
        }
        if (phase == PH_CFG_LOAD_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            if (loaded && config.value0 <= 1u &&
                config.value0 != (enabled ? 1u : 0u)) {
                if (config.value0 && (!mode_id || mode_id == 0xffffffffu)) {
                    b_ui_copy(ui.status_text, "保存的 R3D 模式不可用");
                    return begin_status_ui(api);
                }
                b_ui_copy(ui.status_text, "正在恢复 R3D NE");
                return submit_enabled(api, config.value0, 1u);
            }
            return begin_status_ui(api);
        }
        if (phase == PH_ACTION_WAIT) {
            if (reply.result == FX_BUSY && retries++ < 16u)
                return submit_enabled(api, target_enabled, reload);
            if (reply.result != FX_OK) {
                b_ui_copy(ui.status_text, "R3D NE 操作失败");
                return submit_status(api, STATUS_REFRESH);
            }
            return submit_status(api, reload ? STATUS_CONFIG_VERIFY :
                                             STATUS_USER_VERIFY);
        }
        if (phase == PH_CFG_SAVE_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            b_ui_copy(ui.status_text, loaded ? "R3D NE 已应用并保存" :
                                              "已应用，保存失败");
            return begin_status_ui(api);
        }
        if (phase == PH_UI) {
            int advanced = b_ui_advance(&ui, &client, api, &reply);
            if (advanced < 0) return 6;
            if (!advanced) return 0;
            ui_ready = 1;
            phase = PH_POLL;
        } else if (phase == PH_POLL) {
            FxUiEvent event;
            int fresh = b_ui_take_event(&ui, &reply, &event);
            if (fresh < 0) return 7;
            if (fresh > 0) return process_ui_event(api, &event);
        }
    }

    if (phase == PH_START) {
        b_ui_init(&ui, "R3D NE", FX_UI_SWITCH, "R3D NE",
                  0, 0u, 0u, "刷新状态");
        phase = PH_OPEN_WAIT;
        if (fx_sdk_open(&client, api, R3D_BINDING, 1u) != FX_OK) return 8;
        return 0;
    }
    if (phase == PH_POLL && fx_sdk_events(&client, api) != FX_OK) return 9;
    return 0;
}
