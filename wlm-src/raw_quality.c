/* Interactive RAW-quality choice with explicit apply and reboot restore. */
#include "fenestra_sdk.h"
#include "b_interactive.h"

#define RAWQ_BINDING "camera.photo.raw_quality"
#define RAWQ_CONFIG "A:/DCIM/100NCZ63/b_rawq.cfg"
#define RAWQ_MAGIC 0x52513231u
#define RAWQ_OPTIONS 8u

enum { RAWQ_STATUS = 0u, RAWQ_SET = 1u, RAWQ_RESTORE = 2u };
typedef struct {
    uint32_t expected_revision, control, value;
} RawQualitySet;
_Static_assert(sizeof(RawQualitySet) == 12u, "camera.photo.raw_quality SET ABI");

enum {
    PH_START, PH_OPEN_WAIT, PH_STATUS_WAIT, PH_CFG_LOAD_WAIT, PH_SET_WAIT,
    PH_CFG_SAVE_WAIT, PH_UI, PH_POLL
};
enum { STATUS_BOOT, STATUS_CONFIG_VERIFY, STATUS_USER_VERIFY, STATUS_REFRESH };

static FxSdkClient client;
static BInteractiveUi ui;
static BCardConfig config;
static uint64_t binding;
static uint32_t phase, status_job, retries;
static int ui_ready;
static volatile uint32_t revision, readable, writable, quality, precapture;
static volatile uint32_t target, reload, changed, last_result;

static const char *const quality_labels[RAWQ_OPTIONS] = {
    "0", "1", "2", "4", "6", "8", "10", "12"
};
static const uint32_t quality_values[RAWQ_OPTIONS] = {
    0u, 1u, 2u, 4u, 6u, 8u, 10u, 12u
};

static uint32_t quality_option(uint32_t value) {
    for (uint32_t i = 0u; i < RAWQ_OPTIONS; ++i)
        if (quality_values[i] == value) return i;
    return 0u;
}

static int submit_status(const FxServiceModule *api, uint32_t job) {
    status_job = job;
    phase = PH_STATUS_WAIT;
    return b_status(&client, api, binding) == FX_OK ? 0 : -1;
}

static int submit_quality(const FxServiceModule *api, uint32_t value,
                          uint32_t config_apply) {
    RawQualitySet set = {revision, 0u, value};
    target = value;
    reload = config_apply;
    retries = 0u;
    phase = PH_SET_WAIT;
    return b_call(&client, api, binding, RAWQ_SET, &set, sizeof(set)) == FX_OK ? 0 : -1;
}

static int begin_ui(const FxServiceModule *api, int refresh) {
    if (b_ui_begin(&ui, &client, api, refresh) != 0) return -1;
    phase = PH_UI;
    return 0;
}

static int begin_status_ui(const FxServiceModule *api) {
    ui.option_value = quality_option(quality);
    b_ui_status_u32(&ui, "RAW 画质 ", quality);
    return begin_ui(api, ui_ready);
}

static int process_ui_event(const FxServiceModule *api, const FxUiEvent *event) {
    if (event->control == B_UI_OPTION_ID &&
        (event->event == FX_INPUT_CHANGE || event->event == FX_INPUT_ACCEPT)) {
        if (event->value >= RAWQ_OPTIONS) return begin_status_ui(api);
        uint32_t requested = quality_values[event->value];
        if (!writable) {
            b_ui_copy(ui.status_text, "RAW 画质只读");
            return begin_ui(api, 1);
        }
        if (requested == quality) {
            ui.option_value = event->value;
            return begin_status_ui(api);
        }
        ui.option_value = event->value;
        return submit_quality(api, requested, 0u);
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
                b_ui_copy(ui.status_text, "RAW 画质状态不可用");
                return begin_ui(api, ui_ready);
            }
            revision = b_u32(reply.data + 0u);
            readable = b_u32(reply.data + 4u);
            writable = b_u32(reply.data + 8u);
            quality = b_u32(reply.data + 12u);
            precapture = b_u32(reply.data + 16u);
            if (status_job == STATUS_BOOT) {
                ui.option_value = quality_option(quality);
                b_ui_status_u32(&ui, "RAW 画质 ", quality);
                phase = PH_CFG_LOAD_WAIT;
                if (b_cfg_start_load(&config, &client, api, RAWQ_CONFIG,
                                     RAWQ_MAGIC) != FX_OK) return 5;
                return 0;
            }
            if (status_job == STATUS_REFRESH) {
                b_ui_copy(ui.status_text, "状态已刷新");
                return begin_status_ui(api);
            }
            if (status_job == STATUS_CONFIG_VERIFY) {
                changed = quality == target ? 1u : 0u;
                b_ui_copy(ui.status_text, changed ? "已恢复保存的 RAW 画质" :
                                                  "保存的 RAW 画质未生效");
                return begin_status_ui(api);
            }
            changed = quality == target ? 1u : 0u;
            if (!changed) {
                b_ui_copy(ui.status_text, "RAW 画质设置被拒绝");
                return begin_status_ui(api);
            }
            b_ui_copy(ui.status_text, "RAW 画质已应用，保存中");
            phase = PH_CFG_SAVE_WAIT;
            if (b_cfg_start_save(&config, &client, api, quality, 0u) != FX_OK) {
                b_ui_copy(ui.status_text, "已应用，无法保存");
                return begin_status_ui(api);
            }
            return 0;
        }
        if (phase == PH_CFG_LOAD_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            if (loaded && config.value0 <= 12u &&
                config.value0 != quality && writable) {
                b_ui_copy(ui.status_text, "正在恢复 RAW 画质");
                return submit_quality(api, config.value0, 1u);
            }
            return begin_status_ui(api);
        }
        if (phase == PH_SET_WAIT) {
            if (reply.result == FX_BUSY && retries++ < 16u)
                return submit_quality(api, target, reload);
            if (reply.result != FX_OK) {
                b_ui_copy(ui.status_text, "RAW 画质设置失败");
                return submit_status(api, STATUS_REFRESH);
            }
            return submit_status(api, reload ? STATUS_CONFIG_VERIFY :
                                             STATUS_USER_VERIFY);
        }
        if (phase == PH_CFG_SAVE_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            b_ui_copy(ui.status_text, loaded ? "RAW 画质已应用并保存" :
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
        b_ui_init(&ui, "RAW 画质", FX_UI_CHOICE, "画质",
                  quality_labels, RAWQ_OPTIONS, 0u, "刷新状态");
        phase = PH_OPEN_WAIT;
        if (fx_sdk_open(&client, api, RAWQ_BINDING, 1u) != FX_OK) return 8;
        return 0;
    }
    if (phase == PH_POLL && fx_sdk_events(&client, api) != FX_OK) return 9;
    return 0;
}
