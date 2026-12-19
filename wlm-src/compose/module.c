/* Composition guide + center crosshair (pure public-SDK plugin).
 *
 * Uses only camera.display.scene, the ordinary native UI service and the
 * module-side FxHudDocument compiler. No camera addresses, frame providers or
 * pixel/IRE processing: the geometry layer keeps the static centered-box and
 * +/-12 px crosshair concept ported from the legacy overlay tool.
 */
#include "fenestra_sdk.h"
#include "fenestra_scene_sdk.h"
#include "fenestra_hud.h"
#include "geometry.h"

#define COMPOSE_PAGE_ID 1u
#define COMPOSE_CHOICE_ID 2u
#define COMPOSE_SWITCH_ID 3u
#define COMPOSE_VIEW_WIDTH 1536u /* declared 3:2 logical frame space */
#define COMPOSE_VIEW_HEIGHT 1024u
#define COMPOSE_SCENE_COMMANDS 24u
#define COMPOSE_GUIDE_COLOR 0xFFFFFFu
#define COMPOSE_CROSS_COLOR 0xFFCC33u
#define COMPOSE_GUIDE_THICKNESS 2u
#define COMPOSE_RETRY_POLLS 8u

enum {
    PH_OPEN = 0,
    PH_SCENE_QUERY,
    PH_SCENE_CAPACITY,
    PH_UI_QUERY,
    PH_PUT_PAGE,
    PH_PUT_CHOICE,
    PH_PUT_SWITCH,
    PH_POLL,
    PH_SUBMIT
};

static FxSdkClient client;
static uint32_t phase = PH_OPEN;
static uint64_t scene_binding;
static uint32_t scene_caps;
static uint32_t ui_caps;
static uint32_t aspect_mode = FX_COMPOSE_239;
static uint32_t crosshair_on = 1u;
static uint32_t choice_revision;
static uint32_t switch_revision;
static uint64_t event_serial;
static uint32_t scene_dirty = 1u;
static uint32_t retry_polls;
static FxHudDocument hud;
static FxSceneCommand commands[COMPOSE_SCENE_COMMANDS];

static void zero_bytes(void *destination, uint32_t bytes) {
    uint8_t *p = destination;
    for (uint32_t i = 0u; i < bytes; ++i)
        p[i] = 0u;
}

static void copy_text(char *destination, uint32_t capacity, const char *source) {
    uint32_t i = 0u;
    if (!destination || !capacity)
        return;
    while (source && source[i] && i + 1u < capacity) {
        destination[i] = source[i];
        ++i;
    }
    destination[i] = '\0';
}

static void hud_widget(uint32_t id, uint16_t layer, uint32_t x, uint32_t y,
                       uint32_t width, uint32_t height, uint32_t rgb) {
    FxHudWidget w;
    zero_bytes(&w, (uint32_t)sizeof(w));
    w.id = id;
    w.kind = FX_HUD_RECT;
    w.layer = layer;
    w.x = (uint16_t)x;
    w.y = (uint16_t)y;
    w.w = (uint16_t)width;
    w.h = (uint16_t)height;
    w.flags = FX_HUD_FLAG_VISIBLE | FX_HUD_FLAG_FILLED;
    w.bg_rgb = rgb;
    w.fg_rgb = rgb;
    (void)fx_hud_upsert(&hud, &w);
}

static FxResult compose_build(void) {
    FxComposeBox box;
    FxComposeCross cross;
    FxResult result = fx_hud_init(&hud, COMPOSE_VIEW_WIDTH, COMPOSE_VIEW_HEIGHT);
    if (result != FX_OK)
        return result;
    /* Without scene alpha, use an opaque black scene instead of emitting a
     * transparent clear that the provider cannot implement. */
    fx_hud_set_background(&hud, (scene_caps & FX_SCENE_CAP_ALPHA) ? 0 : 1, 0u);
    if (fx_compose_box(aspect_mode, COMPOSE_VIEW_WIDTH, COMPOSE_VIEW_HEIGHT, &box)) {
        uint32_t t = COMPOSE_GUIDE_THICKNESS;
        hud_widget(10u, FX_HUD_LAYER_UNDERLAY, box.left, box.top, box.width, t, COMPOSE_GUIDE_COLOR);
        hud_widget(11u, FX_HUD_LAYER_UNDERLAY, box.left, box.top + box.height - t, box.width, t,
                   COMPOSE_GUIDE_COLOR);
        hud_widget(12u, FX_HUD_LAYER_UNDERLAY, box.left, box.top, t, box.height, COMPOSE_GUIDE_COLOR);
        hud_widget(13u, FX_HUD_LAYER_UNDERLAY, box.left + box.width - t, box.top, t, box.height,
                   COMPOSE_GUIDE_COLOR);
    }
    if (crosshair_on && fx_compose_crosshair(COMPOSE_VIEW_WIDTH, COMPOSE_VIEW_HEIGHT, &cross)) {
        hud_widget(20u, FX_HUD_LAYER_ALERT, cross.horizontal.x, cross.horizontal.y,
                   cross.horizontal.width, cross.horizontal.height, COMPOSE_CROSS_COLOR);
        hud_widget(21u, FX_HUD_LAYER_ALERT, cross.vertical.x, cross.vertical.y,
                   cross.vertical.width, cross.vertical.height, COMPOSE_CROSS_COLOR);
    }
    return FX_OK;
}

static FxResult send_page(const FxServiceModule *api) {
    FxUiControl page;
    zero_bytes(&page, (uint32_t)sizeof(page));
    page.abi = FX_PLATFORM_ABI;
    page.bytes = (uint32_t)sizeof(page);
    page.id = COMPOSE_PAGE_ID;
    page.kind = FX_UI_PAGE;
    page.flags = FX_UI_VISIBLE | FX_UI_ENABLED |
                 ((ui_caps & FX_UI_CAP_ROOT) ? FX_UI_ROOT : 0u);
    copy_text(page.label, FX_UI_TEXT, "构图向导");
    return fx_sdk_ui(&client, api, &page);
}

static FxResult send_choice(const FxServiceModule *api) {
    FxUiControl choice;
    zero_bytes(&choice, (uint32_t)sizeof(choice));
    choice.abi = FX_PLATFORM_ABI;
    choice.bytes = (uint32_t)sizeof(choice);
    choice.id = COMPOSE_CHOICE_ID;
    choice.parent = COMPOSE_PAGE_ID;
    choice.kind = FX_UI_CHOICE;
    choice.flags = FX_UI_VISIBLE | FX_UI_ENABLED;
    choice.value = aspect_mode;
    choice.option_count = FX_COMPOSE_MODES;
    copy_text(choice.label, FX_UI_TEXT, "框线");
    for (uint32_t i = 0u; i < FX_COMPOSE_MODES; ++i)
        copy_text(choice.options[i], 32u, fx_compose_label(i));
    return fx_sdk_ui(&client, api, &choice);
}

static FxResult send_switch(const FxServiceModule *api) {
    FxUiControl sw;
    zero_bytes(&sw, (uint32_t)sizeof(sw));
    sw.abi = FX_PLATFORM_ABI;
    sw.bytes = (uint32_t)sizeof(sw);
    sw.id = COMPOSE_SWITCH_ID;
    sw.parent = COMPOSE_PAGE_ID;
    sw.kind = FX_UI_SWITCH;
    sw.flags = FX_UI_VISIBLE | FX_UI_ENABLED;
    sw.value = crosshair_on;
    copy_text(sw.label, FX_UI_TEXT, "十字准星");
    return fx_sdk_ui(&client, api, &sw);
}

static FxResult send_scene(const FxServiceModule *api) {
    uint32_t count = 0u;
    FxResult result = compose_build();
    if (result != FX_OK)
        return result;
    result = fx_hud_compile(&hud, commands, COMPOSE_SCENE_COMMANDS, &count);
    if (result != FX_OK || !count)
        return result == FX_OK ? FX_BOUNDS : result;
    if (scene_caps & FX_SCENE_CAP_GLOBAL)
        return fx_sdk_scene_submit_global(&client, api, scene_binding, COMPOSE_VIEW_WIDTH,
                                          COMPOSE_VIEW_HEIGHT, commands, count);
    return fx_sdk_scene_submit(&client, api, scene_binding, COMPOSE_PAGE_ID, COMPOSE_VIEW_WIDTH,
                               COMPOSE_VIEW_HEIGHT, commands, count);
}

static void handle_event(const FxUiEvent *event) {
    uint32_t revision;
    if (!event)
        return;
    if (event->serial && event->serial <= event_serial)
        return;
    if (event->serial)
        event_serial = event->serial;
    revision = fx_sdk_event_revision(event);
    if (event->control == COMPOSE_CHOICE_ID) {
        if ((ui_caps & FX_UI_CAP_EVENT_REVISION) && revision && choice_revision &&
            revision != choice_revision)
            return; /* delayed input against a replaced control */
        if ((event->event == FX_INPUT_CHANGE || event->event == FX_INPUT_ACCEPT) &&
            event->value < FX_COMPOSE_MODES && event->value != aspect_mode) {
            aspect_mode = event->value;
            scene_dirty = 1u;
            retry_polls = 0u;
            phase = PH_PUT_CHOICE;
        }
        return;
    }
    if (event->control == COMPOSE_SWITCH_ID) {
        if ((ui_caps & FX_UI_CAP_EVENT_REVISION) && revision && switch_revision &&
            revision != switch_revision)
            return;
        if (event->event == FX_INPUT_CHANGE && event->value <= 1u) {
            uint32_t value = event->value ? 1u : 0u;
            if (value != crosshair_on) {
                crosshair_on = value;
                scene_dirty = 1u;
                retry_polls = 0u;
                phase = PH_PUT_SWITCH;
            }
        }
        return;
    }
    if (event->control == COMPOSE_PAGE_ID && event->event == FX_INPUT_FOCUS) {
        scene_dirty = 1u;
        retry_polls = 0u;
        phase = PH_SUBMIT;
    }
}

int fenestra_module_entry(const FxModuleServices *base) {
    const FxServiceModule *api;
    if (!base || base->bytes != sizeof(FxServiceModule))
        return 1;
    api = (const FxServiceModule *)base;
    if (api->service_abi != FX_SERVICE_ABI || !api->exchange)
        return 2;
    /* A hidden provider can deny OPEN. Leave the cached request idle until retry. */
    static uint64_t retry_at;
    if (api->time_ms < retry_at) return 0;
    if (client.pending) {
        FxServiceReply reply;
        if (fx_sdk_take(&client, api, &reply) != FX_OK)
            return 0;
        if (reply.result == FX_BUSY)
            return 0; /* retry the same stage on the next entry */
        switch (phase) {
        case PH_OPEN:
            if (reply.result == FX_CAPABILITY && !reply.value[0]) {
                retry_at = api->time_ms + 5000u;
                return 0;
            }
            if (reply.result != FX_OK || !reply.value[0])
                return 3;
            scene_binding = reply.value[0];
            phase = PH_SCENE_QUERY;
            break;
        case PH_SCENE_QUERY: {
            FxSceneInfo info;
            if (reply.result != FX_OK || reply.bytes != sizeof(info))
                return 4;
            zero_bytes(&info, (uint32_t)sizeof(info));
            for (uint32_t i = 0u; i < sizeof(info); ++i)
                ((uint8_t *)&info)[i] = reply.data[i];
            if (info.abi != FX_SCENE_ABI || info.bytes != sizeof(info) ||
                info.format != FX_SCENE_RGBA8 || info.max_commands < COMPOSE_SCENE_COMMANDS)
                return 5;
            if (!(info.capabilities & (FX_SCENE_CAP_GLOBAL | FX_SCENE_CAP_PAGE)))
                return 7;
            scene_caps = info.capabilities;
            phase = PH_SCENE_CAPACITY;
            break;
        }
        case PH_SCENE_CAPACITY: {
            if (reply.result == FX_OK && reply.bytes == sizeof(FxSceneCapacity)) {
                FxSceneCapacity cap;
                zero_bytes(&cap, (uint32_t)sizeof(cap));
                for (uint32_t i = 0u; i < sizeof(cap); ++i)
                    ((uint8_t *)&cap)[i] = reply.data[i];
                if (cap.abi != FX_SCENE_ABI || cap.bytes != sizeof(cap) || !cap.contexts)
                    return 8;
            } else if (reply.result != FX_ARGUMENT && reply.result != FX_CAPABILITY) {
                return 8;
            }
            phase = PH_UI_QUERY;
            break;
        }
        case PH_UI_QUERY: {
            FxUiInfo info;
            if (reply.result != FX_OK || reply.bytes != sizeof(info))
                return 9;
            zero_bytes(&info, (uint32_t)sizeof(info));
            for (uint32_t i = 0u; i < sizeof(info); ++i)
                ((uint8_t *)&info)[i] = reply.data[i];
            if (info.abi != FX_PLATFORM_ABI || info.bytes != sizeof(info) || info.controls < 3u)
                return 10;
            ui_caps = info.capabilities;
            phase = PH_PUT_PAGE;
            break;
        }
        case PH_PUT_PAGE:
            if (reply.result != FX_OK)
                return 11;
            phase = PH_PUT_CHOICE;
            break;
        case PH_PUT_CHOICE:
            if (reply.result != FX_OK)
                return 12;
            choice_revision = (uint32_t)reply.value[0];
            phase = PH_PUT_SWITCH;
            break;
        case PH_PUT_SWITCH:
            if (reply.result != FX_OK)
                return 13;
            switch_revision = (uint32_t)reply.value[0];
            scene_dirty = 1u;
            retry_polls = 0u;
            phase = PH_SUBMIT;
            break;
        case PH_POLL:
            if (reply.result == FX_OK && reply.bytes == sizeof(FxUiEvent)) {
                FxUiEvent event;
                zero_bytes(&event, (uint32_t)sizeof(event));
                for (uint32_t i = 0u; i < sizeof(event); ++i)
                    ((uint8_t *)&event)[i] = reply.data[i];
                handle_event(&event);
            } else if (reply.result != FX_OK && reply.result != FX_EMPTY) {
                return 14;
            }
            if (phase == PH_POLL) {
                if (scene_dirty && !retry_polls)
                    phase = PH_SUBMIT;
                else if (retry_polls)
                    --retry_polls;
            }
            break;
        case PH_SUBMIT:
            if (reply.result == FX_OK) {
                scene_dirty = 0u;
                retry_polls = 0u;
                phase = PH_POLL;
            } else if (reply.result == FX_STATE || reply.result == FX_EMPTY) {
                retry_polls = COMPOSE_RETRY_POLLS;
                phase = PH_POLL;
            } else if (reply.result == FX_BUSY) {
                /* keep PH_SUBMIT and resubmit on the next entry */
            } else {
                return 15;
            }
            break;
        default:
            return 16;
        }
    }
    {
        FxResult result;
        switch (phase) {
        case PH_OPEN:
            result = fx_sdk_open(&client, api, "camera.display.scene", 1u);
            break;
        case PH_SCENE_QUERY:
            result = fx_sdk_platform(&client, api, FX_BIND_CALL, scene_binding, FX_SCENE_QUERY, 0u,
                                     0, 0u);
            break;
        case PH_SCENE_CAPACITY:
            result = fx_sdk_scene_capacity(&client, api, scene_binding);
            break;
        case PH_UI_QUERY:
            result = fx_sdk_ui_query(&client, api, 0u);
            break;
        case PH_PUT_PAGE:
            result = send_page(api);
            break;
        case PH_PUT_CHOICE:
            result = send_choice(api);
            break;
        case PH_PUT_SWITCH:
            result = send_switch(api);
            break;
        case PH_SUBMIT:
            result = send_scene(api);
            break;
        case PH_POLL:
        default:
            result = fx_sdk_events(&client, api);
            break;
        }
        return result == FX_OK ? 0 : 17;
    }
}
