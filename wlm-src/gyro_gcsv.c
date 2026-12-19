/* Interactive Gyro/EVR page: capture switch, manual export, and B_GYRO.CSV. */
#include "fenestra_sdk.h"
#include "b_interactive.h"

#define GYRO_BINDING "camera.motion.gyro"
#define GYRO_CONFIG "A:/DCIM/100NCZ63/b_gyro.cfg"
#define GYRO_OUTPUT "A:/DCIM/100NCZ63/b_gyro.csv"
#define GYRO_MAGIC 0x47595231u
#define GYRO_STATUS 0u
#define GYRO_DRAIN 1u
#define GYRO_MAX_SAMPLES 8u
#define GYRO_SAMPLE_BYTES 24u
#define GYRO_TEXT_CAP 688u

typedef struct {
    FxFileRequest request;
    uint8_t payload[GYRO_TEXT_CAP];
} GyroWritePacket;
_Static_assert(sizeof(GyroWritePacket) == 768u, "Gyro write packet");

enum {
    PH_START, PH_OPEN_WAIT, PH_STATUS_WAIT, PH_CFG_LOAD_WAIT, PH_CFG_SAVE_WAIT,
    PH_DRAIN_WAIT, PH_FILE_OPEN_WAIT, PH_FILE_WRITE_WAIT, PH_FILE_CLOSE_WAIT,
    PH_UI, PH_POLL
};

static FxSdkClient client;
static BInteractiveUi ui;
static BCardConfig config;
static GyroWritePacket packet;
static uint64_t gyro_binding, file_handle;
static uint32_t phase, retries, auto_export, auto_delay, export_user;
static int ui_ready;
static volatile uint32_t format, sample_bytes, rate_hz, capacity, dropped, active;
static volatile uint32_t sample_count, exported_samples, written_bytes;
static volatile uint32_t export_result, save_result, last_result;
static volatile uint64_t sample_t[GYRO_MAX_SAMPLES];
static volatile int16_t sample_g[GYRO_MAX_SAMPLES][6];
static volatile uint16_t sample_evr[GYRO_MAX_SAMPLES];
static volatile uint16_t sample_flags[GYRO_MAX_SAMPLES];
static uint32_t text_len;

static uint32_t put_str(char *out, uint32_t pos, const char *s) {
    while (s && *s && pos < GYRO_TEXT_CAP) out[pos++] = *s++;
    return pos;
}

static uint32_t put_u64(char *out, uint32_t pos, uint64_t value) {
    char digits[24];
    uint32_t count = 0u;
    if (value == 0u) digits[count++] = '0';
    while (value && count < sizeof(digits)) {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (count && pos < GYRO_TEXT_CAP) out[pos++] = digits[--count];
    return pos;
}

static uint32_t put_i16(char *out, uint32_t pos, int16_t value) {
    uint64_t magnitude;
    if (value < 0) {
        if (pos < GYRO_TEXT_CAP) out[pos++] = '-';
        magnitude = (uint64_t)(-(int32_t)value);
    } else {
        magnitude = (uint64_t)value;
    }
    return put_u64(out, pos, magnitude);
}

static void build_csv(void) {
    char *out = (char *)packet.payload;
    uint32_t pos = put_str(out, 0u,
                           "GYROFLOW IMU LOG\nversion,1.3\nid,Nikon_Z6III_Z63Ultra\n"
                           "orientation,XYZ\ntscale,0.000001\ngscale,0.001\n"
                           "t,g0,g1,g2,g3,g4,g5,evr,flags\n");
    for (uint32_t i = 0u; i < sample_count && i < GYRO_MAX_SAMPLES; ++i) {
        pos = put_u64(out, pos, sample_t[i]);
        for (uint32_t axis = 0u; axis < 6u; ++axis) {
            pos = put_str(out, pos, ",");
            pos = put_i16(out, pos, sample_g[i][axis]);
        }
        pos = put_str(out, pos, ",");
        pos = put_u64(out, pos, sample_evr[i]);
        pos = put_str(out, pos, ",");
        pos = put_u64(out, pos, sample_flags[i]);
        pos = put_str(out, pos, "\n");
    }
    text_len = pos;
}

static int submit_status(const FxServiceModule *api) {
    phase = PH_STATUS_WAIT;
    return b_status(&client, api, gyro_binding) == FX_OK ? 0 : -1;
}

static int submit_drain(const FxServiceModule *api, uint32_t user_action) {
    uint32_t maximum = GYRO_MAX_SAMPLES;
    export_user = user_action;
    retries = 0u;
    phase = PH_DRAIN_WAIT;
    return b_call(&client, api, gyro_binding, GYRO_DRAIN,
                  &maximum, sizeof(maximum)) == FX_OK ? 0 : -1;
}

static int begin_ui(const FxServiceModule *api, int refresh) {
    if (b_ui_begin(&ui, &client, api, refresh) != 0) return -1;
    phase = PH_UI;
    return 0;
}

static int begin_status_ui(const FxServiceModule *api) {
    ui.option_value = auto_export ? 1u : 0u;
    b_ui_status_2u(&ui, "样本 ", exported_samples, " 写入字节 ", written_bytes);
    return begin_ui(api, ui_ready);
}

static int start_file_export(const FxServiceModule *api) {
    if (!config.card) {
        b_ui_copy(ui.status_text, "卡文件服务不可用");
        auto_delay = 64u;
        return begin_ui(api, ui_ready);
    }
    b_zero_bytes(&packet.request, (uint32_t)sizeof(packet.request));
    packet.request.mode = FX_FILE_WRITE_TRUNCATE;
    b_ui_copy(packet.request.name, GYRO_OUTPUT);
    phase = PH_FILE_OPEN_WAIT;
    return fx_sdk_platform(&client, api, FX_BIND_CALL, config.card,
                           FX_FILE_OPEN, 0u, &packet.request,
                           sizeof(packet.request)) == FX_OK ? 0 : -1;
}

static int start_config_save(const FxServiceModule *api) {
    save_result = FX_BUSY;
    phase = PH_CFG_SAVE_WAIT;
    if (b_cfg_start_save(&config, &client, api, auto_export, 0u) != FX_OK) {
        b_ui_copy(ui.status_text, "开关已改，配置不可用");
        return begin_ui(api, 1);
    }
    return 0;
}

static int process_ui_event(const FxServiceModule *api, const FxUiEvent *event) {
    if (event->control == B_UI_OPTION_ID && event->event == FX_INPUT_CHANGE) {
        if (event->value > 1u) return begin_ui(api, 1);
        auto_export = event->value;
        ui.option_value = auto_export;
        auto_delay = 64u;
        b_ui_copy(ui.status_text, auto_export ? "自动导出开启" : "自动导出关闭");
        return start_config_save(api);
    }
    if (event->control == B_UI_ACTION_ID && event->event == FX_INPUT_ACTIVATE)
        return submit_drain(api, 1u);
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
            gyro_binding = reply.value[0];
            return submit_status(api);
        }
        if (phase == PH_STATUS_WAIT) {
            if (reply.result == FX_OK && reply.bytes >= 24u) {
                format = b_u32(reply.data + 0u);
                sample_bytes = b_u32(reply.data + 4u);
                rate_hz = b_u32(reply.data + 8u);
                capacity = b_u32(reply.data + 12u);
                dropped = b_u32(reply.data + 16u);
                active = b_u32(reply.data + 20u);
            }
            phase = PH_CFG_LOAD_WAIT;
            if (b_cfg_start_load(&config, &client, api, GYRO_CONFIG,
                                 GYRO_MAGIC) != FX_OK) return 5;
            return 0;
        }
        if (phase == PH_CFG_LOAD_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            if (loaded && config.value0 <= 1u) {
                auto_export = config.value0;
                ui.option_value = auto_export;
                auto_delay = 64u;
            }
            b_ui_status_2u(&ui, "陀螺仪样本 ", exported_samples,
                           " 写入 ", written_bytes);
            return begin_ui(api, 0);
        }
        if (phase == PH_CFG_SAVE_WAIT) {
            int loaded = 0;
            if (!b_cfg_step(&config, &client, api, &reply, &loaded)) return 0;
            save_result = loaded ? FX_OK : FX_IO;
            b_ui_copy(ui.status_text, loaded ? "自动导出设置已保存" :
                                             "开关已改，保存失败");
            return begin_status_ui(api);
        }
        if (phase == PH_DRAIN_WAIT) {
            if (reply.result == FX_BUSY && retries++ < 16u)
                return submit_drain(api, export_user);
            sample_count = 0u;
            if (reply.result == FX_OK && reply.bytes >= GYRO_SAMPLE_BYTES) {
                uint32_t count = b_min_u32(reply.bytes / GYRO_SAMPLE_BYTES,
                                           GYRO_MAX_SAMPLES);
                for (uint32_t i = 0u; i < count; ++i) {
                    const uint8_t *p = reply.data + i * GYRO_SAMPLE_BYTES;
                    sample_t[i] = b_u64(p + 0u);
                    for (uint32_t axis = 0u; axis < 6u; ++axis)
                        sample_g[i][axis] = b_i16(p + 8u + axis * 2u);
                    sample_evr[i] = b_u16(p + 20u);
                    sample_flags[i] = b_u16(p + 22u);
                }
                sample_count = count;
            }
            if (!sample_count) {
                b_ui_copy(ui.status_text, "无可用陀螺仪样本");
                auto_delay = 64u;
                phase = PH_POLL;
                return export_user ? begin_ui(api, ui_ready) : 0;
            }
            exported_samples = sample_count;
            build_csv();
            return start_file_export(api);
        }
        if (phase == PH_FILE_OPEN_WAIT) {
            if (reply.result != FX_OK || !reply.value[0]) {
                written_bytes = 0u;
                export_result = reply.result == FX_OK ? FX_INTEGRITY : reply.result;
                b_ui_copy(ui.status_text, "陀螺仪 CSV 打开失败");
                auto_delay = 64u;
                return begin_ui(api, ui_ready);
            }
            file_handle = reply.value[0];
            packet.request.handle = file_handle;
            packet.request.bytes = text_len;
            packet.request.mode = 0u;
            phase = PH_FILE_WRITE_WAIT;
            if (fx_sdk_platform(&client, api, FX_BIND_CALL, config.card,
                                FX_FILE_WRITE, 0u, &packet,
                                (uint32_t)sizeof(packet.request) + text_len) != FX_OK) return 6;
            return 0;
        }
        if (phase == PH_FILE_WRITE_WAIT) {
            export_result = reply.result;
            written_bytes = reply.result == FX_OK ? (uint32_t)reply.value[0] : 0u;
            FxFileRequest close_request;
            b_zero_bytes(&close_request, (uint32_t)sizeof(close_request));
            close_request.handle = file_handle;
            phase = PH_FILE_CLOSE_WAIT;
            if (fx_sdk_platform(&client, api, FX_BIND_CALL, config.card,
                                FX_FILE_CLOSE, 0u, &close_request,
                                sizeof(close_request)) != FX_OK) return 7;
            return 0;
        }
        if (phase == PH_FILE_CLOSE_WAIT) {
            file_handle = 0u;
            if (reply.result != FX_OK) {
                b_ui_copy(ui.status_text, "陀螺仪 CSV 关闭结果未知");
                return FX_CLOSE;
            }
            b_ui_status_2u(&ui, "已写 ", written_bytes, " 字节；样本 ",
                           exported_samples);
            auto_delay = 64u;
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
            if (auto_export) {
                if (auto_delay) {
                    --auto_delay;
                    return 0;
                }
                return submit_drain(api, 0u);
            }
        }
    }

    if (phase == PH_START) {
        b_ui_init(&ui, "陀螺仪导出", FX_UI_SWITCH, "自动导出",
                  0, 0u, 0u, "立即导出");
        phase = PH_OPEN_WAIT;
        if (fx_sdk_open(&client, api, GYRO_BINDING, 1u) != FX_OK) return 10;
        return 0;
    }
    if (phase == PH_POLL && fx_sdk_events(&client, api) != FX_OK) return 11;
    return 0;
}
