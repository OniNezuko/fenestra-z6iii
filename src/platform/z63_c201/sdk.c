#include "sdk.h"
#include "port.h"
#include "video_controls.h"
#include "record_session.h"
#include "../../card_boot_native.h"
#include "card_boot_profile.h"
#include "fenestra_memory.h"
#include "fenestra_resources.h"
#include "fenestra_z63_raw_quality.h"
#include "photo_color.h"
#include "nraw.h"
#ifdef FX_Z63_H265_QUALITY
#include "h265_quality.h"
#endif
#include "resources.h"
#include "module_api.h"

extern int fx_card_port_boot_aborted(void);
extern int fx_card_port_card_mounted(void);
extern uint32_t fx_z63_raw_setting_get(uint32_t key);
extern uint32_t fx_z63_raw_index_get(void);
extern void fx_z63_raw_index_set(uint32_t index);

/* Host fixtures supply this check and the three native calls as separate substitutes. */
int fx_z63_raw_preimage(int write);
#if defined(__aarch64__)
int fx_z63_raw_preimage(int write) {
    const volatile uint32_t *get = (const volatile uint32_t *)(uintptr_t)fx_z63_raw_setting_get;
    const volatile uint32_t *index = (const volatile uint32_t *)(uintptr_t)fx_z63_raw_index_get;
    if (*get != 0x14337cfbu || *index != 0xa9be57feu) return 0;
    if (!write) return 1;
    const volatile uint32_t *set = (const volatile uint32_t *)(uintptr_t)fx_z63_raw_index_set;
    const volatile uint32_t *keys = (const volatile uint32_t *)(uintptr_t)UINT64_C(0xa02848d0c);
    return *set == 0xd10103ffu && set[0x138u / 4u] == 0x97fc0d7fu &&
        get[6] == 0x14337cffu && get[7] == 0x14337e90u &&
        keys[0] == 0x06000503u && keys[1] == 0x06000502u && keys[2] == 0x06000504u;
}
#endif

static FxResult raw_status(FxZ63RawQuality *state) {
    if (!fx_z63_raw_preimage(0)) return FX_INTEGRITY;
    state->index = fx_z63_raw_index_get();
    state->quality_type = fx_z63_raw_setting_get(0x06000502u);
    state->release_mode = fx_z63_raw_setting_get(0x2026u);
    if (state->index > FX_Z63_RAW_QUALITY_MAX_INDEX) return FX_INTEGRITY;
    uint32_t type = state->index < 6u ? 0u : state->index == 6u ? 1u : 3u;
    if (state->quality_type != type) return FX_BUSY;
    /* The ordinary stock menu confirmation (0x404FC478 item 2/0x57 ->
     * 0x404FC4CC -> 0x404FC5B8) does not read 0x2100/0x208C; those operands
     * belong to the HSFC predicate 0x403BDD94 (release 3..6). Keep the
     * high-speed modes read-only and gate writes on the ordinary release plus
     * the validated preimage only. */
    state->writable = state->release_mode <= 2u && fx_z63_raw_preimage(1);
    return FX_OK;
}

static FxResult raw_quality(const FxServiceRequest *q, FxServiceReply *a) {
    if (!q || !a || q->arg[3]) return FX_ARGUMENT;
    FxZ63RawQualitySet change = {0};
    const int set = q->arg[2] == FX_Z63_RAW_QUALITY_SET;
    if (set) {
        if (q->bytes != sizeof(change)) return FX_ARGUMENT;
        memcpy(&change, q->data, sizeof(change));
        if (change.index > FX_Z63_RAW_QUALITY_MAX_INDEX || change.expected_index > FX_Z63_RAW_QUALITY_MAX_INDEX)
            return FX_ARGUMENT;
    } else if (q->arg[2] != FX_Z63_RAW_QUALITY_GET || q->bytes) return FX_ARGUMENT;

    FxZ63PortState *port = fx_z63_port_state();
    if (!port || !fx_z63_port_admits_modules()) return FX_INTERRUPTED;
    uint32_t idle = 0u;
    if (!atomic_compare_exchange_strong_explicit(&port->raw_quality_lock, &idle, 1u,
                                                 memory_order_acquire, memory_order_relaxed)) return FX_BUSY;
    FxZ63RawQuality state;
    FxResult result = raw_status(&state);
    if (result == FX_OK && set) {
        if (!state.writable) result = FX_CAPABILITY;
        else if (state.index != change.expected_index) result = FX_STALE;
        else if (state.index != change.index) {
            if (!fx_z63_port_admits_modules()) result = FX_INTERRUPTED;
            else {
                fx_z63_raw_index_set(change.index);
                result = raw_status(&state);
                if (result == FX_OK && state.index != change.index) result = FX_IO;
            }
        }
    }
    if (result == FX_OK) {
        memcpy(a->data, &state, sizeof(state));
        a->bytes = sizeof(state);
    }
    atomic_store_explicit(&port->raw_quality_lock, 0u, memory_order_release);
    return result;
}

static const char photo_color_name[] = FX_Z63_PHOTO_COLOR;

static void *allocate(uint32_t bytes, uint32_t pool) {
    return pool ? 0 : fx_card_boot_allocate(0, bytes);
}

static void release(void *p) { fx_card_boot_release(0, p); }

extern int32_t fx_z63_journal_native_open(const char *, uint32_t, uint32_t);

static int upper_ascii(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* Path rules for the native card bindings. Segments are separated by '\'
 * or '/', must not be empty, ".", "..", end in '.' or ' ', or hold control or
 * wildcard characters; at most 8 segments and 96 characters after the drive.
 *
 * Writes (open 0x101/0x301) are kept to the module's own files:
 * A:\FENESTRA\<name> or A:\FENESTRA\<folder>\<name>. Never the PORTS, PLUGINS,
 * FONTS, MODELS or NVM folders, *.BIN / *.WLM (core payload, Port, modules),
 * the startup journal and boot flag (S_*, B_*, P_*) or GATE.CFG. */
static uint32_t path_segments(const char *path, const char *seg[8], uint32_t len[8]) {
    uint32_t count = 0u, length = 0u;
    const char *name = path;
    for (const char *p = path;; ++p) {
        if (*p == '\\' || *p == '/' || !*p) {
            uint32_t n = (uint32_t)(p - name);
            if (!n || name[n - 1u] == '.' || name[n - 1u] == ' ' || name[0] == ' ') return 0u;
            if (count == 8u) return 0u;
            seg[count] = name; len[count] = n; ++count;
            if (!*p) break;
            name = p + 1;
        } else if ((unsigned char)*p < 0x20u || *p == ':' || *p == '*' || *p == '?' || *p == '"' ||
                   *p == '<' || *p == '>' || *p == '|') {
            return 0u;
        }
        if (++length > 96u) return 0u;
    }
    return count;
}
static int segment_is(const char *seg, uint32_t n, const char *word) {
    uint32_t i = 0u;
    for (; i < n; ++i) if (!word[i] || upper_ascii((unsigned char)seg[i]) != word[i]) return 0;
    return !word[i];
}
static int segment_ends(const char *seg, uint32_t n, const char *tail) {
    uint32_t t = 0u;
    while (tail[t]) ++t;
    return n >= t && segment_is(seg + n - t, t, tail);
}
static int drive_root(const char *path) {
    return path && (path[0] == 'A' || path[0] == 'a' || path[0] == 'B' || path[0] == 'b') &&
           path[1] == ':' && path[2] == '\\';
}
static int module_write_path(const char *path) {
    const char *seg[8]; uint32_t len[8];
    if (!path || (path[0] != 'A' && path[0] != 'a') || !drive_root(path)) return 0;
    uint32_t count = path_segments(path + 3, seg, len);
    if (count < 2u || count > 3u || !segment_is(seg[0], len[0], "FENESTRA")) return 0;
    if (count == 3u) {
        static const char *const reserved[] = {"PORTS", "PLUGINS", "FONTS", "MODELS", "NVM"};
        for (uint32_t k = 0u; k < sizeof(reserved) / sizeof(*reserved); ++k)
            if (segment_is(seg[1], len[1], reserved[k])) return 0;
    }
    const char *name = seg[count - 1u]; uint32_t n = len[count - 1u];
    if (n >= 2u && name[1] == '_' &&
        (upper_ascii((unsigned char)name[0]) == 'S' || upper_ascii((unsigned char)name[0]) == 'B' ||
         upper_ascii((unsigned char)name[0]) == 'P'))
        return 0;
    if (segment_is(name, n, "GATE.CFG") || segment_ends(name, n, ".BIN") || segment_ends(name, n, ".WLM"))
        return 0;
    return 1;
}
/* remove/rename: any well-formed A:\ or B:\ path outside A:\FENESTRA (photos,
 * videos), and inside it only what module_write_path() allows. */
static int module_card_path(const char *path) {
    const char *seg[8]; uint32_t len[8];
    if (!drive_root(path)) return 0;
    uint32_t count = path_segments(path + 3, seg, len);
    if (!count) return 0;
    if ((path[0] == 'A' || path[0] == 'a') && segment_is(seg[0], len[0], "FENESTRA"))
        return module_write_path(path);
    return 1;
}

extern uint32_t fx_z63_journal_native_remove(const char *);
extern uint32_t fx_z63_pixel_card_rename(const char *, const char *);

static uint32_t remove_file(const char *path) {
    if (!module_card_path(path) || fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return UINT32_MAX;
    return fx_z63_journal_native_remove(path);
}

static uint32_t rename_file(const char *from, const char *to) {
    if (!module_card_path(from) || !module_card_path(to) ||
        fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return UINT32_MAX;
    return fx_z63_pixel_card_rename(from, to);
}

static int32_t open_read(const char *path, uint32_t flags, uint32_t attributes) {
    if (!path || attributes) return -1;
    if (!flags) return fx_card_boot_open(0, path, FX_TEXT_READ);
    if ((flags != 0x101u && flags != 0x301u) || !module_write_path(path) ||
        fx_card_port_boot_aborted() || !fx_card_port_card_mounted())
        return -1;
    return fx_z63_journal_native_open(path, flags, 0u);
}

static uint32_t read_file(int32_t fd, void *data, uint32_t bytes, uint32_t *actual) {
    return fx_card_boot_read_native(0, fd, data, bytes, actual);
}

static uint32_t close_file(int32_t fd) { return fx_card_boot_close(0, fd); }

/* The same card functions, with the same path rules, for the Port's built-in
 * features that came from modules (psmerge_builtin.c). */
int32_t fx_z63_card_open(const char *path, uint32_t flags);
uint32_t fx_z63_card_read(int32_t fd, void *data, uint32_t bytes, uint32_t *actual);
uint32_t fx_z63_card_close(int32_t fd);
uint32_t fx_z63_card_remove(const char *path);
int32_t fx_z63_card_open(const char *path, uint32_t flags) { return open_read(path, flags, 0u); }
uint32_t fx_z63_card_read(int32_t fd, void *data, uint32_t bytes, uint32_t *actual)
{
    return read_file(fd, data, bytes, actual);
}
uint32_t fx_z63_card_close(int32_t fd) { return close_file(fd); }
uint32_t fx_z63_card_remove(const char *path) { return remove_file(path); }

static FxResult card_files(void *context, uint32_t op, const FxNamedBinding *binding, FxPlatformOwner *owner,
                           uint64_t token, uint64_t *cookie, const FxServiceRequest *q, FxServiceReply *a) {
    if (op != FX_RESOURCE_CALL)
        return fx_native_resource(context, op, binding, owner, token, cookie, q, a);
    if (!q || !a || q->arg[3]) return FX_ARGUMENT;
    switch (q->arg[2]) {
        case FX_FILE_OPEN: {
            if (q->bytes != sizeof(FxFileRequest)) return FX_ARGUMENT;
            FxFileRequest request;
            memcpy(&request, q->data, sizeof(request));
            if (request.mode != FX_FILE_READ_ONLY) return FX_CAPABILITY;
            /* Relative names resolve below A:\FENESTRA in the shared provider. */
            if ((request.name[0] == 'B' || request.name[0] == 'b') && request.name[1] == ':') return FX_CAPABILITY;
            break;
        }
        case FX_FILE_READ:
            break;
        case FX_FILE_CLOSE:
            return fx_native_resource(context, op, binding, owner, token, cookie, q, a);
        case FX_FILE_QUERY: {
            FxResult result = fx_native_resource(context, op, binding, owner, token, cookie, q, a);
            if (result != FX_OK) return result;
            if (a->bytes != sizeof(FxFileInfo)) return FX_INTEGRITY;
            FxFileInfo info;
            memcpy(&info, a->data, sizeof(info));
            info.operations &= (1u << FX_FILE_OPEN) | (1u << FX_FILE_READ) | (1u << FX_FILE_CLOSE) | (1u << FX_FILE_QUERY);
            memcpy(a->data, &info, sizeof(info));
            return FX_OK;
        }
        default:
            return FX_CAPABILITY;
    }
    if (fx_card_port_boot_aborted()) return FX_INTERRUPTED;
    if (!fx_card_port_card_mounted()) return FX_TIMEOUT;
    return fx_native_resource(context, op, binding, owner, token, cookie, q, a);
}

enum { CARD_FILES = 1u, RAW_QUALITY = 3u, VIDEO = 4u, PHOTO_COLOR = 5u,
       RECORD_SESSION = 6u, NRAW_TIER = 7u, ASSETS = 8u, H265_QUALITY = 9u,
       DEBUG_BRIDGE = 10u, DISPLAY_SCENE = 11u, AI_MODEL = 12u,
       PREVIEW_FRAME = 13u, MOTION_GYRO = 14u, R3D_NE = 15u,
       SENSOR_WINDOW = 16u, VIDEO_COLOR = 17u };
extern FxResult fx_z63_debug_resource(FxZ63PortState *, uint32_t, FxPlatformOwner *,
                                      uint64_t, uint64_t *, const FxServiceRequest *,
                                      FxServiceReply *) __attribute__((weak));
#ifdef FX_Z63_EMBEDDED
extern FxResult fx_native_scene_resource(void *, uint32_t, const FxNamedBinding *,
                                          FxPlatformOwner *, uint64_t, uint64_t *,
                                          const FxServiceRequest *, FxServiceReply *);
#else
extern FxResult fx_native_scene_resource(void *, uint32_t, const FxNamedBinding *,
                                          FxPlatformOwner *, uint64_t, uint64_t *,
                                          const FxServiceRequest *,
                                          FxServiceReply *) __attribute__((weak));
#endif

static int gate_allows(const char *id) {
    FxZ63PortState *port = fx_z63_port_state();
    if (!port) return 0;
    if (!atomic_load_explicit(&port->fenestra_gate_enforced, memory_order_acquire))
        return 1;
    return port->fenestra_allowed_fn &&
        port->fenestra_allowed_fn(&port->fenestra_adapter, id);
}

static int any_feature_allowed(void) {
    FxZ63PortState *port = fx_z63_port_state();
    if (!port) return 0;
    if (!atomic_load_explicit(&port->fenestra_gate_enforced, memory_order_acquire))
        return 1;
    return port->fenestra_adapter.gate.master_on &&
        port->fenestra_adapter.gate.armed_mask != 0u;
}

static FxResult readonly_extension(const char *feature, uint32_t op) {
    if (op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) return FX_OK;
    if (!gate_allows(feature)) return FX_CAPABILITY;
    if (op == FX_RESOURCE_ATTACH)
        return fx_z63_port_admits_modules() ? FX_OK : FX_INTERRUPTED;
    return FX_CAPABILITY;
}

static const struct {
    uint32_t address;
    const char *feature;
} readonly_bindings[] = {
    {AI_MODEL, "ai_model_switch"},
    {PREVIEW_FRAME, "false_color"},
    {MOTION_GYRO, "gyro_gcsv"},
    {R3D_NE, "r3d_ne"},
    {SENSOR_WINDOW, "nraw_tier"},
};

static int text_equal(const char *a, const char *b) {
    if (!a || !b) return 0;
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int video_binding_allowed(const FxNamedBinding *binding) {
    if (!binding || !binding->name) return 0;
    if (text_equal(binding->name, "camera.video.paired_exposure"))
        return gate_allows("paired_hdr");
    if (text_equal(binding->name, "camera.video.record_session"))
        return gate_allows("prores_ctrl") || gate_allows("paired_hdr");
    if (text_equal(binding->name, "camera.video.controls") ||
        text_equal(binding->name, "camera.video.codec_prores") ||
        text_equal(binding->name, "z63.video.controls"))
        return gate_allows("prores_ctrl");
    return gate_allows("prores_ctrl") || gate_allows("video_color_lut");
}

static const char *video_color_feature(const FxNamedBinding *binding) {
    if (binding && binding->name &&
        text_equal(binding->name, "camera.video.desqueeze"))
        return "desqueeze";
    return "video_color_lut";
}

static FxResult resource(void *context, uint32_t op, const FxNamedBinding *binding, FxPlatformOwner *owner,
                         uint64_t token, uint64_t *cookie, const FxServiceRequest *q, FxServiceReply *a) {
    if (binding->address == VIDEO) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !video_binding_allowed(binding))
            return FX_CAPABILITY;
        return fx_z63_video_resource(op, owner, token, cookie, q, a);
    }
    if (binding->address == CARD_FILES) {
        if (op == FX_RESOURCE_CALL && !any_feature_allowed())
            return FX_CAPABILITY;
        return card_files(context, op, binding, owner, token, cookie, q, a);
    }
    if (binding->address == PHOTO_COLOR) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("photo_presets"))
            return FX_CAPABILITY;
        return fx_z63_photo_color(op, q, a);
    }
    if (binding->address == RECORD_SESSION) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("paired_hdr") && !gate_allows("prores_ctrl"))
            return FX_CAPABILITY;
        return fx_z63_record_resource(op, owner, token, cookie, q, a);
    }
    if (binding->address == NRAW_TIER) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("nraw_tier"))
            return FX_CAPABILITY;
        return fx_z63_nraw_resource(op, owner, token, cookie, q, a);
    }
#ifdef FX_Z63_H265_QUALITY
    if (binding->address == H265_QUALITY) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("h265_quality"))
            return FX_CAPABILITY;
        return fx_z63_h265_quality_resource(op, owner, token, cookie, q, a);
    }
#endif
    if (binding->address == ASSETS) return fx_z63_assets_resource(op, q, a);
    if (binding->address == DISPLAY_SCENE) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("compose"))
            return FX_CAPABILITY;
#ifdef FX_Z63_EMBEDDED
        return fx_native_scene_resource(context, op, binding, owner, token, cookie, q, a);
#else
        return fx_native_scene_resource
            ? fx_native_scene_resource(context, op, binding, owner, token, cookie, q, a)
            : FX_CAPABILITY;
#endif
    }
    if (binding->address == DEBUG_BRIDGE) {
        if (op != FX_RESOURCE_DETACH && op != FX_RESOURCE_PANIC &&
            !gate_allows("debug_bridge"))
            return FX_CAPABILITY;
        FxZ63PortState *port = fx_z63_port_state();
        return port && fx_z63_debug_resource
            ? fx_z63_debug_resource(port, op, owner, token, cookie, q, a)
            : FX_CAPABILITY;
    }
    if (binding->address == VIDEO_COLOR)
        return readonly_extension(video_color_feature(binding), op);
    for (size_t i = 0u; i < sizeof(readonly_bindings) / sizeof(readonly_bindings[0]); ++i) {
        if (binding->address == readonly_bindings[i].address)
            return readonly_extension(readonly_bindings[i].feature, op);
    }
    return FX_CAPABILITY;
}

#define NATIVE_FUNCTION(name, fn) {name, FX_BIND_FUNCTION, FX_CALL_U64_8, 1u, 0u, FX_SDK_NATIVE, 0u, (uintptr_t)(fn), {0}}
static const char raw_quality_name[] = FX_Z63_RAW_QUALITY_BINDING;
static const char assets_name[] = FX_Z63_ASSETS_BINDING;
static const FxNamedBinding bindings[] = {
    NATIVE_FUNCTION("rtos.memory.allocate", allocate),
    NATIVE_FUNCTION("rtos.memory.release", release),
    NATIVE_FUNCTION("camera.card.open", open_read),
    NATIVE_FUNCTION("camera.card.read", read_file),
    NATIVE_FUNCTION("camera.card.close", close_file),
    /* Native resident services (fenestra_z63_module.h). */
    NATIVE_FUNCTION("z63.code.patch", fx_z63_code_patch),
    NATIVE_FUNCTION("z63.code.release", fx_z63_code_release),
    NATIVE_FUNCTION("z63.module.rows", fx_z63_module_rows),
    NATIVE_FUNCTION("z63.ui.ready", fx_z63_ui_ready),
    /* Firmware functions at the same addresses and ABIs as the z63-c202
     * profile (C2.02 derives from C2.01; each start checked in the C2.01 EG). */
    NATIVE_FUNCTION("rtos.task.create", UINT64_C(0x4018afb8)),
    NATIVE_FUNCTION("rtos.task.resume", UINT64_C(0x4018b53c)),
    NATIVE_FUNCTION("rtos.task.delay", UINT64_C(0x4018ddc8)),
    NATIVE_FUNCTION("rtos.task.status", UINT64_C(0x4018c8cc)),
    NATIVE_FUNCTION("camera.card.write", UINT64_C(0x402e37e0)),
    NATIVE_FUNCTION("camera.card.seek64", UINT64_C(0x402e38bc)),
    NATIVE_FUNCTION("camera.card.remove", remove_file),
    NATIVE_FUNCTION("camera.card.rename", rename_file),
    NATIVE_FUNCTION("camera.card.directory.open", UINT64_C(0x402e695c)),
    NATIVE_FUNCTION("camera.card.directory.next", UINT64_C(0x402e6a0c)),
    NATIVE_FUNCTION("camera.card.directory.close", UINT64_C(0x402e6a5c)),
    NATIVE_FUNCTION("rtos.mmu.attributes", UINT64_C(0x401706ac)),
    NATIVE_FUNCTION("rtos.mmu.invalidate", UINT64_C(0x4017077c)),
    NATIVE_FUNCTION("rtos.mmu.invalidate-all", UINT64_C(0x401707c8)),
    NATIVE_FUNCTION("rtos.mmu.map", UINT64_C(0x40170194)),
    NATIVE_FUNCTION("rtos.mmu.mapped", UINT64_C(0x40170678)),
    NATIVE_FUNCTION("rtos.mmu.protect", UINT64_C(0x40170138)),
    NATIVE_FUNCTION("rtos.mmu.translate", UINT64_C(0x40170498)),
    NATIVE_FUNCTION("rtos.mmu.unmap", UINT64_C(0x401701c8)),
    NATIVE_FUNCTION("rtos.mmu.context.attributes", UINT64_C(0x40175248)),
    NATIVE_FUNCTION("rtos.mmu.context.map", UINT64_C(0x40174ccc)),
    NATIVE_FUNCTION("rtos.mmu.context.protect", UINT64_C(0x401752f4)),
    NATIVE_FUNCTION("rtos.mmu.context.translate", UINT64_C(0x401751dc)),
    NATIVE_FUNCTION("rtos.mmu.context.unmap", UINT64_C(0x401744c0)),
    NATIVE_FUNCTION("rtos.mmu.context.walk", UINT64_C(0x40174744)),
    NATIVE_FUNCTION("rtos.spinlock.init", UINT64_C(0x40176b50)),
    NATIVE_FUNCTION("rtos.spinlock.try-lock", UINT64_C(0x40176c18)),
    NATIVE_FUNCTION("rtos.spinlock.unlock", UINT64_C(0x40176cc0)),
    {.name = "rtos.mmu.context", .kind = FX_BIND_TABLE, .abi = FX_CALL_BYTES, .version = 1u,
     .flags = FX_BIND_READ | FX_BIND_ESCAPE, .capabilities = FX_SDK_NATIVE,
     .address = UINT64_C(0xa04edb048), .bytes = 88u},
    {.name = "card.files", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE, .version = 1u,
     .capabilities = FX_SDK_FILES, .address = CARD_FILES},
    {.name = "camera.display.scene", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE, .version = 1u,
     .capabilities = FX_SDK_MENU, .address = DISPLAY_SCENE},
    {.name = raw_quality_name, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE, .version = FX_Z63_RAW_QUALITY_VERSION,
     .capabilities = FX_SDK_BINDING, .address = RAW_QUALITY},
    {.name = Z63_VIDEO_BINDING, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = Z63_VIDEO_BINDING_VERSION, .capabilities = FX_SDK_BINDING, .address = VIDEO},
    {.name = "camera.video.controls", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO},
    {.name = "camera.video.codec_prores", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO},
    {.name = photo_color_name, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = FX_Z63_PHOTO_COLOR_VERSION, .capabilities = FX_SDK_BINDING, .address = PHOTO_COLOR},
    {.name = Z63_RECORD_BINDING, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = Z63_RECORD_BINDING_VERSION, .capabilities = FX_SDK_BINDING, .address = RECORD_SESSION},
    {.name = "camera.video.record_session", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = RECORD_SESSION},
    {.name = "camera.video.paired_exposure", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = RECORD_SESSION},
    {.name = Z63_NRAW_BINDING, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = Z63_NRAW_BINDING_VERSION, .capabilities = FX_SDK_BINDING, .address = NRAW_TIER},
    {.name = "camera.video.codec_nraw", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = NRAW_TIER},
#ifdef FX_Z63_H265_QUALITY
    {.name = Z63_H265_BINDING, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = Z63_H265_BINDING_VERSION, .capabilities = FX_SDK_BINDING, .address = H265_QUALITY},
    {.name = "camera.video.quality", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = H265_QUALITY},
#endif
    {.name = assets_name, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = FX_Z63_ASSETS_VERSION, .capabilities = FX_SDK_BINDING, .address = ASSETS},
    {.name = "camera.ai.model", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = AI_MODEL},
    {.name = "camera.video.preview_frame", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = PREVIEW_FRAME},
    {.name = "camera.motion.gyro", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = MOTION_GYRO},
    {.name = "camera.video.r3d_ne", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = R3D_NE},
    {.name = "camera.sensor.window", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = SENSOR_WINDOW},
    {.name = "camera.video.color", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO_COLOR},
    {.name = "camera.video.monitor_lut", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO_COLOR},
    {.name = "camera.video.desqueeze", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO_COLOR},
    {.name = "camera.video.noise", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO_COLOR},
    {.name = "camera.sensor.black_level", .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = 1u, .capabilities = FX_SDK_BINDING, .address = VIDEO_COLOR},
    {.name = FX_Z63_DEBUG_BINDING, .kind = FX_BIND_DEVICE, .abi = FX_CALL_DEVICE,
     .version = FX_Z63_DEBUG_BINDING_VERSION, .capabilities = FX_SDK_BINDING,
     .address = DEBUG_BRIDGE},
};

static FxResult sdk_resource(void *context, uint32_t op, const FxNamedBinding *binding, FxPlatformOwner *owner,
                             uint64_t token, uint64_t *cookie, const FxServiceRequest *q, FxServiceReply *a) {
    if (binding->address != RAW_QUALITY) return resource(context, op, binding, owner, token, cookie, q, a);
    if (op == FX_RESOURCE_DETACH || op == FX_RESOURCE_PANIC) return FX_OK;
    if (!gate_allows("raw_quality")) return FX_CAPABILITY;
    if (op == FX_RESOURCE_CALL) return raw_quality(q, a);
    if (op == FX_RESOURCE_ATTACH) return fx_z63_port_admits_modules() ? FX_OK : FX_INTERRUPTED;
    return FX_CAPABILITY;
}

const FxPlatform *fx_z63_sdk_platform(void) {
    static const FxPlatform platform = {
        .abi = FX_PLATFORM_ABI, .count = sizeof(bindings) / sizeof(bindings[0]),
        .model = "Nikon Z6III", .firmware = "C 2.01", .identity = FX_BOOT_APPLICATION_SHA,
        .bindings = bindings, .io = {.resource = sdk_resource}, .module_identity = FX_BOOT_APPLICATION_SHA,
    };
    return &platform;
}
