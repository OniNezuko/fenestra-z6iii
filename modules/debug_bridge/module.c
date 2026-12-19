#include "fenestra_sdk.h"
#include "fenestra_memory.h"
#include "z63_debug_bridge.h"

enum {
    UI_PAGE = 1,
    UI_STATUS,
    UI_ENABLE,
    UI_DISABLE,
    UI_INFO,
};
enum {
    PENDING_NONE,
    PENDING_OPEN,
    PENDING_UI,
    PENDING_EVENTS,
    PENDING_ENABLE,
    PENDING_DISABLE,
    PENDING_POLL,
    PENDING_ACK,
};

static FxSdkClient client;
static uint32_t pending_action;
static uint32_t ui_row = UI_PAGE;
static uint32_t ui_dirty = 1u;
static uint32_t revision[UI_INFO + 1u];
static uint64_t binding;
static uint32_t local_action;
static uint32_t turn_poll;
static uint32_t enabled;
static uint32_t selftest_runs;
static uint32_t ui_refreshes;
static uint32_t trigger_failures;
static uint32_t handled_trigger;
static uint32_t ack_sequence;
static uint32_t ack_result;
static uint32_t open_failed;
static FxZ63DebugBindingStatus bridge;
static FxResult last_result;

static void text_copy(char *out, uint32_t capacity, const char *text) {
    uint32_t i = 0u;
    if (!text || !capacity) return;
    while (i + 1u < capacity && text[i]) {
        out[i] = text[i];
        ++i;
    }
    out[i] = 0;
}

static void append_number(char *out, uint32_t capacity, uint32_t value) {
    uint32_t at = 0u;
    while (at + 1u < capacity && out[at]) ++at;
    if (at + 1u >= capacity) return;
    char digits[10];
    uint32_t count = 0u;
    do {
        digits[count++] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value && count < sizeof(digits));
    while (count && at + 1u < capacity) out[at++] = digits[--count];
    out[at] = 0;
}
static void append_text(char *out, uint32_t capacity, const char *text) {
    uint32_t at = 0u;
    while (at + 1u < capacity && out[at]) ++at;
    while (text && *text && at + 1u < capacity) out[at++] = *text++;
    out[at] = 0;
}

static const char *status_text(void) {
    if (!binding) return "Service unavailable on this port.";
    if (last_result != FX_OK) {
        return enabled ? "Enabled; last request was rejected."
                       : "Request rejected; debug bridge is disabled.";
    }
    if (!enabled) return "Disabled. PTP closed; Flash/NVM blocked.";
    return "Enabled. RAM debug active; Flash/NVM blocked.";
}

static void info_text(char *out, uint32_t capacity) {
    out[0] = 0;
    text_copy(out, capacity, "Host triggers: ");
    append_number(out, capacity, selftest_runs + ui_refreshes);
    append_text(out, capacity, " ok, ");
    append_number(out, capacity, trigger_failures);
    append_text(out, capacity, " failed");
}

static FxResult submit_enable(const FxServiceModule *api, uint32_t operation) {
    return fx_sdk_platform(&client, api, FX_BIND_CALL, binding, operation, 0u, 0, 0u);
}

static FxResult submit_ui(const FxServiceModule *api) {
    FxUiControl control = {
        .abi = FX_PLATFORM_ABI,
        .bytes = sizeof(control),
        .id = ui_row,
        .parent = ui_row == UI_PAGE ? 0u : UI_PAGE,
        .kind = FX_UI_ACTION,
        .flags = FX_UI_VISIBLE,
    };
    if (ui_row == UI_PAGE) {
        control.kind = FX_UI_PAGE;
        text_copy(control.label, sizeof(control.label), "Debug bridge");
    } else if (ui_row == UI_STATUS) {
        control.kind = FX_UI_DIALOG;
        control.flags |= FX_UI_ENABLED;
        text_copy(control.label, sizeof(control.label), "USB debug status");
        text_copy(control.text, sizeof(control.text), status_text());
    } else if (ui_row == UI_ENABLE) {
        control.flags |= binding && !enabled ? FX_UI_ENABLED : 0u;
        text_copy(control.label, sizeof(control.label), "Enable USB debug");
    } else if (ui_row == UI_DISABLE) {
        control.flags |= binding && enabled ? FX_UI_ENABLED : 0u;
        text_copy(control.label, sizeof(control.label), "Disable USB debug");
    } else {
        control.kind = FX_UI_DIALOG;
        control.flags |= FX_UI_ENABLED;
        text_copy(control.label, sizeof(control.label), "Debug trigger state");
        char text[48] = {0};
        info_text(text, sizeof(text));
        text_copy(control.text, sizeof(control.text), text);
    }
    return fx_sdk_ui(&client, api, &control);
}

static void take_port_status(const FxServiceReply *reply) {
    if (reply->result != FX_OK || reply->bytes != sizeof(FxZ63DebugBindingStatus)) return;
    memcpy(&bridge, reply->data, sizeof(bridge));
    enabled = bridge.enable ? 1u : 0u;
    if (!bridge.attached) {
        binding = 0u;
        ui_dirty = 1u;
    }
}

static void execute_trigger(const FxServiceReply *reply) {
    if (reply->result != FX_OK || reply->bytes != sizeof(FxZ63DebugBindingStatus)) return;
    take_port_status(reply);
    if (!binding || !enabled) return;
    if (!bridge.trigger_sequence || bridge.trigger_sequence == handled_trigger) return;
    uint32_t result = 0u;
    if (bridge.trigger_action == FX_Z63_DEBUG_TRIGGER_SELFTEST) {
        ++selftest_runs;
    } else if (bridge.trigger_action == FX_Z63_DEBUG_TRIGGER_UI_REFRESH) {
        ++ui_refreshes;
        ui_dirty = 1u;
    } else {
        result = 1u;
    }
    if (result) ++trigger_failures;
    handled_trigger = bridge.trigger_sequence;
    ack_sequence = bridge.trigger_sequence;
    ack_result = result;
    ui_dirty = 1u;
}

static void take_reply(const FxServiceModule *api, const FxServiceReply *reply) {
    switch (pending_action) {
    case PENDING_OPEN:
        if (reply->result == FX_OK && reply->value[0] &&
            reply->value[1] == FX_BIND_DEVICE && reply->value[2] == FX_CALL_DEVICE) {
            binding = reply->value[0];
            open_failed = 0u;
            ui_dirty = 1u;
        } else {
            binding = 0u;
            open_failed = 1u;
            ui_row = UI_PAGE;
            ui_dirty = 1u;
        }
        break;
    case PENDING_UI:
        if (reply->result == FX_OK) {
            revision[ui_row] = (uint32_t)reply->value[0];
            if (ui_row >= UI_INFO) {
                ui_row = UI_PAGE;
                ui_dirty = 0u;
            } else {
                ++ui_row;
            }
        } else if (reply->result != FX_BUSY) {
            ui_row = UI_PAGE;
            ui_dirty = 1u;
        }
        break;
    case PENDING_EVENTS:
        if (reply->result == FX_OK && reply->bytes == sizeof(FxUiEvent)) {
            FxUiEvent event;
            memcpy(&event, reply->data, sizeof(event));
            if (event.event == FX_INPUT_ACTIVATE &&
                event.reserved == revision[event.control]) {
                if (event.control == UI_ENABLE && !enabled) local_action = 1u;
                else if (event.control == UI_DISABLE && enabled) local_action = 2u;
            }
        }
        break;
    case PENDING_ENABLE:
        take_port_status(reply);
        last_result = reply->result;
        local_action = 0u;
        if (reply->result == FX_OK && enabled) turn_poll = 1u;
        ui_dirty = 1u;
        break;
    case PENDING_DISABLE:
        take_port_status(reply);
        last_result = reply->result;
        local_action = 0u;
        enabled = 0u;
        ui_dirty = 1u;
        break;
    case PENDING_POLL:
        execute_trigger(reply);
        turn_poll = 0u;
        break;
    case PENDING_ACK:
        take_port_status(reply);
        ack_sequence = 0u;
        ack_result = 0u;
        ui_dirty = 1u;
        break;
    default:
        break;
    }
    pending_action = PENDING_NONE;
    (void)api;
}

int fenestra_module_entry(const FxModuleServices *base) {
    const uint32_t required = FX_SDK_QUERY | FX_SDK_MENU | FX_SDK_BINDING;
    if (!base || base->bytes != sizeof(FxServiceModule)) return 1;
    const FxServiceModule *api = (const FxServiceModule *)base;
    if (api->service_abi != FX_SERVICE_ABI || api->base.abi != FX_ABI ||
        api->base.bytes != sizeof(*api)) return 2;
    if ((api->capabilities & required) != required) return 3;

    if (client.pending) {
        FxServiceReply reply;
        const FxResult taken = fx_sdk_take(&client, api, &reply);
        if (taken == FX_BUSY) return 0;
        if (taken != FX_OK) return 4;
        take_reply(api, &reply);
        return 0;
    }
    if (!binding && !open_failed) {
        if (fx_sdk_open(&client, api, FX_Z63_DEBUG_BINDING,
                        FX_Z63_DEBUG_BINDING_VERSION) != FX_OK)
            return 0;
        pending_action = PENDING_OPEN;
        return 0;
    }
    if (ack_sequence) {
        const FxZ63DebugTriggerAck ack = {ack_sequence, ack_result};
        if (fx_sdk_platform(&client, api, FX_BIND_CALL, binding,
                            FX_Z63_DEBUG_BIND_ACK_TRIGGER, 0u, &ack, sizeof(ack)) != FX_OK)
            return 0;
        pending_action = PENDING_ACK;
        return 0;
    }
    if (ui_dirty) {
        if (submit_ui(api) != FX_OK) return 0;
        pending_action = PENDING_UI;
        return 0;
    }
    if (local_action == 1u) {
        if (submit_enable(api, FX_Z63_DEBUG_BIND_ENABLE) != FX_OK) return 0;
        pending_action = PENDING_ENABLE;
        return 0;
    }
    if (local_action == 2u) {
        if (submit_enable(api, FX_Z63_DEBUG_BIND_DISABLE) != FX_OK) return 0;
        pending_action = PENDING_DISABLE;
        return 0;
    }
    if (enabled && turn_poll) {
        if (submit_enable(api, FX_Z63_DEBUG_BIND_POLL) != FX_OK) return 0;
        pending_action = PENDING_POLL;
        return 0;
    }
    if (fx_sdk_events(&client, api) != FX_OK) return 0;
    pending_action = PENDING_EVENTS;
    turn_poll = enabled ? 1u : 0u;
    return 0;
}
