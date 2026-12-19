/* Interactive false-color page: Auto-refresh switch, Refresh action, IRE readback. */
#include "fenestra_sdk.h"
#include "b_interactive.h"

#define PREVIEW_BINDING "camera.video.preview_frame"
#define PREVIEW_STATUS 0u
#define PREVIEW_ACQUIRE 1u
#define PREVIEW_READ 2u
#define PREVIEW_RELEASE 3u

typedef struct {
    uint32_t x, y, w, h;
} PreviewAcquire;
typedef struct {
    uint32_t lease_id, offset, bytes;
} PreviewRead;
_Static_assert(sizeof(PreviewAcquire) == 16u, "camera.video.preview_frame ACQUIRE ABI");
_Static_assert(sizeof(PreviewRead) == 12u, "camera.video.preview_frame READ ABI");

enum {
    PH_START, PH_OPEN_WAIT, PH_STATUS_WAIT, PH_ACQUIRE_WAIT, PH_READ_WAIT,
    PH_RELEASE_WAIT, PH_UI, PH_POLL
};

static FxSdkClient client;
static BInteractiveUi ui;
static uint64_t binding;
static uint32_t phase, retries, auto_refresh, auto_delay;
static int ui_ready;
static volatile uint32_t format, stride, width, height, pack_mode, max_lease;
static volatile uint32_t lease_id, sequence, frame_bytes, frame_stride;
static volatile uint32_t read_bytes, pixel_checksum, ire_buckets, last_result;

static int submit_status(const FxServiceModule *api) {
    phase = PH_STATUS_WAIT;
    return b_status(&client, api, binding) == FX_OK ? 0 : -1;
}

static int begin_ui(const FxServiceModule *api, int refresh) {
    if (b_ui_begin(&ui, &client, api, refresh) != 0) return -1;
    phase = PH_UI;
    return 0;
}

static int submit_release(const FxServiceModule *api) {
    uint32_t id = lease_id;
    phase = PH_RELEASE_WAIT;
    return b_call(&client, api, binding, PREVIEW_RELEASE, &id, 4u) == FX_OK ? 0 : -1;
}

static int process_ui_event(const FxServiceModule *api, const FxUiEvent *event) {
    if (event->control == B_UI_OPTION_ID && event->event == FX_INPUT_CHANGE) {
        if (event->value > 1u) return begin_ui(api, 1);
        auto_refresh = event->value;
        ui.option_value = auto_refresh;
        auto_delay = 0u;
        if (!auto_refresh) {
            b_ui_copy(ui.status_text, "自动刷新关闭");
            return begin_ui(api, 1);
        }
        b_ui_copy(ui.status_text, "自动刷新开启");
        return submit_status(api);
    }
    if (event->control == B_UI_ACTION_ID && event->event == FX_INPUT_ACTIVATE) {
        auto_delay = 0u;
        return submit_status(api);
    }
    return begin_ui(api, 1);
}

int fenestra_module_entry(const FxModuleServices *base) {
    const FxServiceModule *api = 0;
    int checked = b_client_check(base, &api);
    if (checked) return checked;
    const uint32_t required = FX_SDK_QUERY | FX_SDK_MENU | FX_SDK_BINDING;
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
            return submit_status(api);
        }
        if (phase == PH_STATUS_WAIT) {
            if (reply.result != FX_OK || reply.bytes < 24u) {
                b_ui_copy(ui.status_text, "预览状态不可用");
                auto_delay = 32u;
                return begin_ui(api, ui_ready);
            }
            format = b_u32(reply.data + 0u);
            stride = b_u32(reply.data + 4u);
            width = b_u32(reply.data + 8u);
            height = b_u32(reply.data + 12u);
            pack_mode = b_u32(reply.data + 16u);
            max_lease = b_u32(reply.data + 20u);
            if (!max_lease || !width || !height || !stride) {
                b_ui_copy(ui.status_text, "无可用预览帧");
                auto_delay = 32u;
                return begin_ui(api, ui_ready);
            }
            PreviewAcquire acquire = {0u, 0u, b_min_u32(width, 32u),
                                      b_min_u32(height, 32u)};
            phase = PH_ACQUIRE_WAIT;
            if (b_call(&client, api, binding, PREVIEW_ACQUIRE,
                       &acquire, sizeof(acquire)) != FX_OK) return 5;
            return 0;
        }
        if (phase == PH_ACQUIRE_WAIT) {
            if (reply.result == FX_BUSY && retries++ < 16u) {
                PreviewAcquire acquire = {0u, 0u, b_min_u32(width, 32u),
                                          b_min_u32(height, 32u)};
                if (b_call(&client, api, binding, PREVIEW_ACQUIRE,
                           &acquire, sizeof(acquire)) != FX_OK) return 6;
                return 0;
            }
            if (reply.result != FX_OK || reply.bytes < 32u) {
                b_ui_copy(ui.status_text, "预览获取失败");
                auto_delay = 32u;
                return begin_ui(api, ui_ready);
            }
            lease_id = b_u32(reply.data + 0u);
            sequence = b_u32(reply.data + 4u);
            format = b_u32(reply.data + 8u);
            frame_stride = b_u32(reply.data + 12u);
            width = b_u32(reply.data + 16u);
            height = b_u32(reply.data + 20u);
            pack_mode = b_u32(reply.data + 24u);
            frame_bytes = b_u32(reply.data + 28u);
            PreviewRead read = {lease_id, 0u, b_min_u32(frame_bytes, 128u)};
            phase = PH_READ_WAIT;
            if (b_call(&client, api, binding, PREVIEW_READ,
                       &read, sizeof(read)) != FX_OK) return 7;
            return 0;
        }
        if (phase == PH_READ_WAIT) {
            if (reply.result == FX_OK && reply.bytes > 0u) {
                uint32_t sum = 0u, buckets = 0u;
                uint32_t bytes = b_min_u32(reply.bytes, 128u);
                for (uint32_t i = 0u; i < bytes; ++i) {
                    uint32_t value = reply.data[i];
                    sum += value;
                    buckets |= 1u << (value >> 5u);
                }
                read_bytes = bytes;
                pixel_checksum = sum;
                ire_buckets = buckets;
                b_ui_status_2u(&ui, "IRE 校验 ", pixel_checksum,
                               " 分组 ", ire_buckets);
            } else {
                b_ui_copy(ui.status_text, "预览读取失败");
            }
            return submit_release(api);
        }
        if (phase == PH_RELEASE_WAIT) {
            if (reply.result != FX_OK) {
                b_ui_copy(ui.status_text, "预览释放结果未知");
                return FX_CLOSE;
            }
            lease_id = 0u;
            auto_delay = 32u;
            return begin_ui(api, ui_ready);
        }
        if (phase == PH_UI) {
            int advanced = b_ui_advance(&ui, &client, api, &reply);
            if (advanced < 0) return 8;
            if (!advanced) return 0;
            ui_ready = 1;
            phase = PH_POLL;
        } else if (phase == PH_POLL) {
            FxUiEvent event;
            int fresh = b_ui_take_event(&ui, &reply, &event);
            if (fresh < 0) return 9;
            if (fresh > 0) return process_ui_event(api, &event);
            if (auto_refresh) {
                if (auto_delay) {
                    --auto_delay;
                    return 0;
                }
                return submit_status(api);
            }
        }
    }

    if (phase == PH_START) {
        b_ui_init(&ui, "伪色", FX_UI_SWITCH, "自动刷新",
                  0, 0u, 0u, "立即刷新");
        phase = PH_OPEN_WAIT;
        if (fx_sdk_open(&client, api, PREVIEW_BINDING, 1u) != FX_OK) return 10;
        return 0;
    }
    if (phase == PH_POLL && fx_sdk_events(&client, api) != FX_OK) return 11;
    return 0;
}
