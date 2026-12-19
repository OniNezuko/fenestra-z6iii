/* Interactive photo preset choice and explicit stock restore with persistence. */
#include "fenestra_sdk.h"
#include "b_interactive.h"

#define PHOTO_BINDING "camera.photo.color"
#define PHOTO_CONFIG "A:/DCIM/100NCZ63/b_photo.cfg"
#define PHOTO_MAGIC 0x50483131u
#define PHOTO_OPTIONS 2u

enum { COLOR_STATUS = 0u, COLOR_SET = 1u, COLOR_RESTORE = 2u };
typedef struct {
    uint32_t expected_revision, pc_variant, wb_mode, wb_variant;
    uint32_t flags, ab, gm, reserved;
} PhotoColorSet;
_Static_assert(sizeof(PhotoColorSet) == 32u, "camera.photo.color SET ABI");

enum {
    PH_START, PH_OPEN_WAIT, PH_STATUS_WAIT, PH_CFG_LOAD_WAIT, PH_ACTION_WAIT,
    PH_CFG_SAVE_WAIT, PH_UI, PH_POLL
};
enum { STATUS_BOOT, STATUS_CONFIG_VERIFY, STATUS_USER_VERIFY, STATUS_REFRESH };

static FxSdkClient client;
static BInteractiveUi ui;
static BCardConfig config;
static uint64_t binding;
static uint32_t phase, status_job, retries, action_restore;
static int ui_ready;
static volatile uint32_t revision, readable, writable, pc_variant, wb_mode;
static volatile uint32_t wb_variant, flags, ab, gm, observed_preset;
static volatile uint32_t target_preset, reload, changed, last_result;

static const char *const preset_labels[PHOTO_OPTIONS] = {
    "默认", "人像日光"
};

static int submit_status(const FxServiceModule *api, uint32_t job) {
    status_job = job;
    phase = PH_STATUS_WAIT;
    return b_status(&client, api, binding) == FX_OK ? 0 : -1;
}

static int submit_preset(const FxServiceModule *api, uint32_t preset,
                         uint32_t config_apply) {
    target_preset = preset;
    reload = config_apply;
    retries = 0u;
    phase = PH_ACTION_WAIT;
    action_restore = preset == 0u;
    if (action_restore)
        return b_call(&client, api, binding, COLOR_RESTORE, 0, 0u) == FX_OK ? 0 : -1;
    PhotoColorSet set = {revision, 5u, 7u, 0u, 0u, 0u, 0u, 0u};
    return b_call(&client, api, binding, COLOR_SET, &set, sizeof(set)) == FX_OK ? 0 : -1;
}

static int begin_ui(const FxServiceModule *api, int refresh) {
    if (b_ui_begin(&ui, &client, api, refresh) != 0) return -1;
    phase = PH_UI;
    return 0;
}

static void status_text(void) {
        b_ui_copy(ui.status_text, observed_preset ? "人像日光已启用" : "默认色彩已启用");
}

static int begin_status_ui(const FxServiceModule *api) {
    ui.option_value = observed_preset;
    status_text();
    return begin_ui(api, ui_ready);
}

static void read_status(const FxServiceReply *reply) {
    revision = b_u32(reply->data + 0u);
    readable = b_u32(reply->data + 4u);
    writable = b_u32(reply->data + 8u);
    pc_variant = b_u32(reply->data + 12u);
    wb_mode = b_u32(reply->data + 16u);
    wb_variant = b_u32(reply->data + 20u);
    flags = b_u32(reply->data + 24u);
    ab = b_u32(reply->data + 28u);
    gm = b_u32(reply->data + 32u);
    observed_preset = (pc_variant == 5u && wb_mode == 7u &&
                       wb_variant == 0u && ab == 0u && gm == 0u) ? 1u : 0u;
}

static int process_ui_event(const FxServiceModule *api, const FxUiEvent *event) {
    if (event->control == B_UI_OPTION_ID &&
        (event->event == FX_INPUT_CHANGE || event->event == FX_INPUT_ACCEPT)) {
        if (event->value >= PHOTO_OPTIONS) return begin_status_ui(api);
        if (!writable) {
            b_ui_copy(ui.status_text, "录制中照片色彩只读");
            return begin_ui(api, 1);
        }
        if (event->value == observed_preset) {
            ui.option_value = observed_preset;
            return begin_status_ui(api);
        }
        ui.option_value = event->value;
        return submit_preset(api, event->value, 0u);
    }
    if (event->control == B_UI_ACTION_ID && event->event == FX_INPUT_ACTIVATE) {
        if (!writable) {
            b_ui_copy(ui.status_text, "录制中无法恢复");
            return begin_ui(api, 1);
        }
        return submit_preset(api, 0u, 0u);
    }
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
            if (reply.result != FX_OK || reply.bytes < 36u) {
                b_ui_copy(ui.status_text, "照片色彩状态不可用");
                return begin_ui(api, ui_ready);
            }
            read_status(&reply);
            if (status_job == STATUS_BOOT) {
                ui.option_value = observed_preset;
                status_text();
                phase = PH_CFG_LOAD_WAIT;
                if (b_cfg_start_load(&config, &client, api, PHOTO_CONFIG,
                                     PHOTO_MAGIC) != FX_OK) return 5;
                return 0;
            }
            if (status_job == STATUS_REFRESH) {
                b_ui_copy(ui.status_text, "状态已刷新");
                return begin_status_ui(api);
            }
            if (status_job == STATUS_CONFIG_VERIFY) {
                changed = observed_preset == target_preset ? 1u : 0u;
                b_ui_copy(ui.status_text, changed ? "已恢复保存的照片预设" :
                                                  "保存的照片预设未生效");
                return begin_status_ui(api);
            }
            changed = observed_preset == target_preset ? 1u : 0u;
            if (!changed) {
                b_ui_copy(ui.status_text, "照片预设未生效");
                return begin_status_ui(api);
            }
            b_ui_copy(ui.status_text, "照片预设已应用，保存中");
            phase = PH_CFG_SAVE_WAIT;
            if (b_cfg_start_save(&config, &client, api, observed_preset, 0u) != FX_OK) {
                b_ui_copy(ui.status_text, "已应用，无法保存");
                return begin_status_ui(api);
            }
            return 0;
        }
        if (phase == PH_CFG_LOAD_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            if (loaded && config.value0 < PHOTO_OPTIONS && writable &&
                config.value0 != observed_preset) {
                b_ui_copy(ui.status_text, "正在恢复照片预设");
                return submit_preset(api, config.value0, 1u);
            }
            return begin_status_ui(api);
        }
        if (phase == PH_ACTION_WAIT) {
            if (reply.result == FX_BUSY && retries++ < 16u)
                return submit_preset(api, target_preset, reload);
            if (reply.result != FX_OK) {
                b_ui_copy(ui.status_text, "照片预设操作失败");
                return submit_status(api, STATUS_REFRESH);
            }
            return submit_status(api, reload ? STATUS_CONFIG_VERIFY :
                                             STATUS_USER_VERIFY);
        }
        if (phase == PH_CFG_SAVE_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            b_ui_copy(ui.status_text, loaded ? "照片预设已应用并保存" :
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
        b_ui_init(&ui, "照片预设", FX_UI_CHOICE, "预设",
    preset_labels, PHOTO_OPTIONS, 0u, "恢复默认");
        phase = PH_OPEN_WAIT;
        if (fx_sdk_open(&client, api, PHOTO_BINDING, 1u) != FX_OK) return 8;
        return 0;
    }
    if (phase == PH_POLL && fx_sdk_events(&client, api) != FX_OK) return 9;
    return 0;
}
