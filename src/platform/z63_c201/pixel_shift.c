#include "pixel_shift.h"
#include "psmerge_builtin.h"
#include "fenestra_gate.h"
#include "item51.h"
#include "port.h"
#include "fenestra_memory.h"

static size_t text_len(const char *text)
{
    size_t length = 0u;
    while (text && text[length])
        ++length;
    return length;
}

#if defined(__aarch64__)
static int text_cmp(const char *left, const char *right)
{
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return (uint8_t)*left - (uint8_t)*right;
}
#endif

#if defined(__aarch64__)
extern uint32_t fx_z63_directory_open(const char *, int32_t *);
extern uint32_t fx_z63_directory_next(int32_t, void *);
extern uint32_t fx_z63_directory_close(int32_t);
extern uint32_t fx_z63_raw_setting_get(uint32_t);
#else
extern int fx_z63_test_pixel_shift_scan(FxZ63PortState *) __attribute__((weak));
#endif

static int size_valid(uint32_t size)
{
    return size == 4u || size == 8u || size == 16u || size == 32u;
}

static uint32_t selected_count(uint32_t mask)
{
    uint32_t count = 0u;
    while (mask) {
        count += mask & 1u;
        mask >>= 1;
    }
    return count;
}

static int editable(FxZ63PortState *port)
{
    return port && fx_z63_pixel_shift_allowed(port) &&
           atomic_load_explicit(&port->pixel_shift.busy, memory_order_acquire) == 0u;
}

int fx_z63_pixel_shift_allowed(const FxZ63PortState *port)
{
    if (!port || !fx_z63_item51_master(&port->item51))
        return 0;
    return fx_z63_fenestra_feature_allowed(port, FX_Z63_PIXEL_FEATURE_ID);
}

void fx_z63_pixel_shift_reset(FxZ63PortState *port)
{
    if (!port)
        return;
    FxZ63PixelShift *state = &port->pixel_shift;
    atomic_store_explicit(&state->cancel, 1u, memory_order_release);
    atomic_store_explicit(&state->group_size, 4u, memory_order_release);
    atomic_store_explicit(&state->selected_mask, 0u, memory_order_release);
    atomic_store_explicit(&state->last_result, FX_INTERRUPTED, memory_order_release);
    atomic_store_explicit(&state->last_status, 0u, memory_order_release);
    atomic_store_explicit(&state->progress_staged, 0u, memory_order_release);
    atomic_store_explicit(&state->progress_total, 0u, memory_order_release);
    if (atomic_load_explicit(&state->busy, memory_order_acquire) == 0u)
        atomic_store_explicit(&state->merge_state, FX_Z63_PIXEL_MERGE_IDLE, memory_order_release);
    state->frame_count = 0u;
    state->scanned = 0u;
    state->runner = 0;
    state->runner_ctx = 0;
}

uint32_t fx_z63_pixel_shift_size(const FxZ63PortState *port)
{
    if (!port)
        return 4u;
    uint32_t size = atomic_load_explicit(&port->pixel_shift.group_size, memory_order_acquire);
    return size_valid(size) ? size : 4u;
}

uint32_t fx_z63_pixel_shift_selected(const FxZ63PortState *port)
{
    if (!port)
        return 0u;
    return selected_count(atomic_load_explicit(&port->pixel_shift.selected_mask,
                                               memory_order_acquire));
}

int fx_z63_pixel_shift_cycle_size(FxZ63PortState *port)
{
    if (!editable(port))
        return 0;
    uint32_t current = fx_z63_pixel_shift_size(port);
    uint32_t next = current == 4u ? 8u : current == 8u ? 16u :
                    current == 16u ? 32u : 4u;
    atomic_store_explicit(&port->pixel_shift.group_size, next, memory_order_release);
    atomic_store_explicit(&port->pixel_shift.selected_mask, 0u, memory_order_release);
    return 1;
}

int fx_z63_pixel_shift_toggle(FxZ63PortState *port, uint32_t index)
{
    if (!editable(port) || index >= FX_Z63_PIXEL_MAX_FRAMES ||
        index >= port->pixel_shift.frame_count)
        return 0;
    uint32_t bit = UINT32_C(1) << index;
    uint32_t old = atomic_load_explicit(&port->pixel_shift.selected_mask, memory_order_acquire);
    atomic_store_explicit(&port->pixel_shift.selected_mask, old ^ bit, memory_order_release);
    return 1;
}

int fx_z63_pixel_shift_clear(FxZ63PortState *port)
{
    if (!editable(port))
        return 0;
    atomic_store_explicit(&port->pixel_shift.selected_mask, 0u, memory_order_release);
    return 1;
}

int fx_z63_pixel_shift_group_valid(const FxZ63PortState *port, uint32_t *count)
{
    if (count)
        *count = 0u;
    if (!fx_z63_pixel_shift_allowed(port))
        return 0;
    uint32_t size = fx_z63_pixel_shift_size(port);
    uint32_t selected = fx_z63_pixel_shift_selected(port);
    if (count)
        *count = selected;
    return size_valid(size) && selected == size && selected <= port->pixel_shift.frame_count;
}

int fx_z63_pixel_shift_set_frames(FxZ63PortState *port,
                                  const char *const *paths, const uint64_t *bytes,
                                  uint32_t count)
{
    if (!port || count > FX_Z63_PIXEL_MAX_FRAMES || (count && (!paths || !bytes)))
        return 0;
    FxZ63PixelShift *state = &port->pixel_shift;
    state->frame_count = 0u;
    atomic_store_explicit(&state->selected_mask, 0u, memory_order_release);
    for (uint32_t i = 0u; i < count; ++i) {
        if (!paths[i] || !paths[i][0])
            return 0;
        size_t length = text_len(paths[i]);
        if (length == 0u || length >= sizeof(state->frames[i].path))
            return 0;
        memcpy(state->frames[i].path, paths[i], length + 1u);
        state->frames[i].bytes = bytes[i];
        state->frame_count = i + 1u;
    }
    state->scanned = 1u;
    return 1;
}

static int lowercase(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch;
}

static int is_nef_name(const char *name)
{
    size_t length = text_len(name);
    if (length < 5u)
        return 0;
    const char *tail = name + length - 4u;
    return tail[0] == '.' && lowercase(tail[1]) == 'n' &&
           lowercase(tail[2]) == 'e' && lowercase(tail[3]) == 'f';
}

int fx_z63_pixel_shift_output_path(const char *input, char *out, uint32_t capacity)
{
    if (!input || !out || capacity < 14u)
        return 0;
    size_t length = text_len(input);
    if (length < 5u || length >= FX_Z63_PIXEL_PATH_BYTES)
        return 0;
    if (!is_nef_name(input))
        return 0;
    size_t stem = length - 4u;
    static const char suffix[] = "_MERGED.NEFX";
    if (stem + sizeof(suffix) > capacity)
        return 0;
    memcpy(out, input, stem);
    memcpy(out + stem, suffix, sizeof(suffix));
    return 1;
}

int fx_z63_pixel_shift_on_complete(FxZ63PortState *port, uint32_t status)
{
    if (!port || !fx_z63_pixel_shift_allowed(port))
        return 0;
    atomic_store_explicit(&port->pixel_shift.last_status, status, memory_order_release);
    if (atomic_load_explicit(&port->pixel_shift.busy, memory_order_acquire) == 0u)
        atomic_store_explicit(&port->pixel_shift.merge_state,
                              status == 0u ? FX_Z63_PIXEL_MERGE_IDLE
                                           : FX_Z63_PIXEL_MERGE_FAILED,
                              memory_order_release);
    return 1;
}

typedef struct {
    FxZ63PortState *port;
    const nefx_observer *outer;
} MergeObserver;

static int merge_cancelled(void *ctx)
{
    MergeObserver *observer = (MergeObserver *)ctx;
    if (!fx_z63_pixel_shift_allowed(observer->port) ||
        atomic_load_explicit(&observer->port->pixel_shift.cancel, memory_order_acquire) != 0u)
        return 1;
    return observer->outer && observer->outer->cancelled &&
           observer->outer->cancelled(observer->outer->ctx) != 0;
}

static void merge_progress(void *ctx, nefx_progress_phase phase,
                           uint64_t staged, uint64_t total)
{
    MergeObserver *observer = (MergeObserver *)ctx;
    atomic_store_explicit(&observer->port->pixel_shift.progress_staged, (uint32_t)staged,
                          memory_order_release);
    atomic_store_explicit(&observer->port->pixel_shift.progress_total, (uint32_t)total,
                          memory_order_release);
    if (observer->outer && observer->outer->progress)
        observer->outer->progress(observer->outer->ctx, phase, staged, total);
}

nefx_status fx_z63_pixel_shift_merge(FxZ63PortState *port,
                                     const nefx_job *job,
                                     const nefx_source *source,
                                     const nefx_sink *sink,
                                     const nefx_observer *observer)
{
    if (!port || !job)
        return NEFX_INVALID_ARGUMENT;
    if (!fx_z63_pixel_shift_allowed(port))
        return NEFX_INVALID_ARGUMENT;
    uint32_t selected = 0u;
    if (!fx_z63_pixel_shift_group_valid(port, &selected) ||
        job->frame_count != selected)
        return NEFX_INVALID_ARGUMENT;
    nefx_output output;
    nefx_status status = nefx_merge_plan(job, &output);
    if (status != NEFX_OK)
        return status;
    uint32_t expected = 0u;
    if (atomic_compare_exchange_strong_explicit(&port->pixel_shift.busy, &expected, 1u,
                                                memory_order_acq_rel, memory_order_acquire) == 0)
        return NEFX_STAGE_FAILED;

    FxZ63PixelShift *state = &port->pixel_shift;
    atomic_store_explicit(&state->cancel, 0u, memory_order_release);
    atomic_store_explicit(&state->merge_state, FX_Z63_PIXEL_MERGE_RUNNING, memory_order_release);
    atomic_store_explicit(&state->progress_staged, 0u, memory_order_release);
    atomic_store_explicit(&state->progress_total, output.width * output.height,
                          memory_order_release);
    MergeObserver context = {port, observer};
    nefx_observer wrapped = {&context, merge_cancelled, merge_progress};
    status = nefx_merge_run(job, source, sink, &wrapped, &state->workspace);
    atomic_store_explicit(&state->last_result, (uint32_t)status, memory_order_release);
    atomic_store_explicit(&state->merge_state,
                          status == NEFX_OK ? FX_Z63_PIXEL_MERGE_DONE :
                          status == NEFX_CANCELLED ? FX_Z63_PIXEL_MERGE_CANCELLED :
                                                     FX_Z63_PIXEL_MERGE_FAILED,
                          memory_order_release);
    atomic_store_explicit(&state->busy, 0u, memory_order_release);
    return status;
}

void fx_z63_pixel_shift_set_runner(FxZ63PortState *port,
                                   FxZ63PixelShiftRunner runner, void *ctx)
{
    if (!port)
        return;
    port->pixel_shift.runner = runner;
    port->pixel_shift.runner_ctx = ctx;
}

int fx_z63_pixel_shift_run_selected(FxZ63PortState *port)
{
    if (!port || !fx_z63_pixel_shift_allowed(port))
        return FX_STATE;
    uint32_t selected = 0u;
    if (!fx_z63_pixel_shift_group_valid(port, &selected) ||
        atomic_load_explicit(&port->pixel_shift.busy, memory_order_acquire) != 0u)
        return FX_STATE;
    if (!port->pixel_shift.runner) {
        atomic_store_explicit(&port->pixel_shift.last_result, FX_CAPABILITY,
                              memory_order_release);
        atomic_store_explicit(&port->pixel_shift.merge_state, FX_Z63_PIXEL_MERGE_FAILED,
                              memory_order_release);
        return FX_CAPABILITY;
    }
    int result = port->pixel_shift.runner(port, port->pixel_shift.runner_ctx);
    atomic_store_explicit(&port->pixel_shift.last_result, (uint32_t)result,
                          memory_order_release);
    if (atomic_load_explicit(&port->pixel_shift.busy, memory_order_acquire) == 0u)
        atomic_store_explicit(&port->pixel_shift.merge_state,
                              result == FX_OK ? FX_Z63_PIXEL_MERGE_DONE
                                              : FX_Z63_PIXEL_MERGE_FAILED,
                              memory_order_release);
    return result;
}

#if defined(__aarch64__)
static uint32_t read_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | (uint32_t)data[1] << 8 |
           (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

static int entry_name(const uint8_t *raw, char *out, uint32_t capacity)
{
    uint32_t limit = capacity - 1u;
    if (raw[14u] || raw[15u]) {
        for (uint32_t i = 0u; i < limit; ++i) {
            uint32_t ch = (uint32_t)raw[14u + 2u * i] |
                          (uint32_t)raw[15u + 2u * i] << 8;
            if (!ch) {
                out[i] = 0;
                return i != 0u;
            }
            if (ch > 127u)
                return 0;
            out[i] = (char)ch;
        }
        return 0;
    }
    for (uint32_t i = 0u; i < limit && i < 12u; ++i) {
        if (!raw[i]) {
            if (!i)
                return 0;
            out[i] = 0;
            return 1;
        }
        if (raw[i] > 127u)
            return 0;
        out[i] = (char)raw[i];
    }
    if (limit < 12u)
        return 0;
    out[12] = 0;
    return 1;
}

static int append_path(char *out, uint32_t capacity, const char *dir, const char *name)
{
    size_t dlen = text_len(dir);
    size_t nlen = text_len(name);
    if (dlen + 1u + nlen + 1u > capacity)
        return 0;
    memcpy(out, dir, dlen);
    out[dlen] = '\\';
    memcpy(out + dlen + 1u, name, nlen + 1u);
    return 1;
}

static int scan_directory(FxZ63PortState *port, const char *path, uint32_t depth)
{
    int32_t directory = -1;
    uint32_t status = fx_z63_directory_open(path, &directory);
    if (status || directory < 0)
        return status == UINT32_C(0x80000010) ? 1 : 0;
    uint8_t raw[0x220] __attribute__((aligned(8)));
    int ok = 1;
    for (;;) {
        status = fx_z63_directory_next(directory, raw);
        if (status == UINT32_C(0x80000030))
            break;
        if (status) {
            ok = 0;
            break;
        }
        char name[64];
        if (!entry_name(raw, name, (uint32_t)sizeof(name)) ||
            text_cmp(name, ".") == 0 || text_cmp(name, "..") == 0)
            continue;
        uint8_t attributes = raw[0x20e];
        if ((attributes & 0x10u) != 0u) {
            if (depth < 2u) {
                char child[FX_Z63_PIXEL_PATH_BYTES];
                if (!append_path(child, (uint32_t)sizeof(child), path, name) ||
                    !scan_directory(port, child, depth + 1u)) {
                    ok = 0;
                    break;
                }
            }
            continue;
        }
        if (!is_nef_name(name) || port->pixel_shift.frame_count >= FX_Z63_PIXEL_MAX_FRAMES)
            continue;
        FxZ63PixelFrame *frame = &port->pixel_shift.frames[port->pixel_shift.frame_count];
        if (!append_path(frame->path, (uint32_t)sizeof(frame->path), path, name)) {
            ok = 0;
            break;
        }
        frame->bytes = (uint64_t)read_u32(raw + 0x218) |
                       (uint64_t)read_u32(raw + 0x21c) << 32;
        ++port->pixel_shift.frame_count;
    }
    if (fx_z63_directory_close(directory))
        ok = 0;
    return ok;
}

static void sort_frames(FxZ63PixelShift *state)
{
    for (uint32_t i = 1u; i < state->frame_count; ++i) {
        FxZ63PixelFrame key = state->frames[i];
        uint32_t j = i;
        while (j > 0u && text_cmp(state->frames[j - 1u].path, key.path) > 0) {
            state->frames[j] = state->frames[j - 1u];
            --j;
        }
        state->frames[j] = key;
    }
}
#endif

int fx_z63_pixel_shift_scan(FxZ63PortState *port)
{
    if (!editable(port))
        return 0;
    FxZ63PixelShift *state = &port->pixel_shift;
    state->frame_count = 0u;
    state->scanned = 0u;
    atomic_store_explicit(&state->selected_mask, 0u, memory_order_release);
    int ok = 0;
#if defined(__aarch64__)
    ok = scan_directory(port, "A:\\DCIM", 0u);
    if (ok) {
        sort_frames(state);
        uint32_t preferred = fx_z63_raw_setting_get(UINT32_C(0x02000601));
        if (preferred <= 3u)
            atomic_store_explicit(&state->group_size, 4u << preferred, memory_order_release);
    } else {
        state->frame_count = 0u;
    }
#else
    if (fx_z63_test_pixel_shift_scan)
        ok = fx_z63_test_pixel_shift_scan(port);
#endif
    state->scanned = ok ? 1u : 0u;
    return ok;
}

static uint32_t append_u16(uint16_t *dst, uint32_t cap, uint32_t pos,
                           const uint16_t *src)
{
    while (src && *src && pos + 1u < cap)
        dst[pos++] = *src++;
    dst[pos] = 0u;
    return pos;
}

static uint32_t append_u32(uint16_t *dst, uint32_t cap, uint32_t pos, uint32_t value)
{
    char digits[12];
    uint32_t length = 0u;
    if (!value) {
        digits[length++] = '0';
    } else {
        while (value && length < sizeof(digits)) {
            digits[length++] = (char)('0' + value % 10u);
            value /= 10u;
        }
    }
    while (length > 0u && pos + 1u < cap)
        dst[pos++] = (uint16_t)(uint8_t)digits[--length];
    dst[pos] = 0u;
    return pos;
}

static uint32_t append_ascii(uint16_t *dst, uint32_t cap, uint32_t pos,
                             const char *src, uint32_t limit)
{
    for (uint32_t i = 0u; src && src[i] && i < limit && pos + 1u < cap; ++i)
        dst[pos++] = (uint16_t)(uint8_t)src[i];
    dst[pos] = 0u;
    return pos;
}

static const char *base_name(const char *path)
{
    const char *name = path;
    for (const char *p = path; p && *p; ++p)
        if (*p == '\\' || *p == '/')
            name = p + 1;
    return name;
}

int fx_z63_pixel_shift_text(FxZ63PortState *port, int32_t language,
                            int32_t id, const uint16_t **text, uint32_t *bytes)
{
    if (!port || !text || !bytes || id < (int32_t)FX_Z63_PIXEL_TEXT_BASE ||
        id >= (int32_t)FX_Z63_PIXEL_TEXT_END)
        return 0;
    uint32_t li = language == 9 ? 1u : 0u;
    FxZ63PixelShift *state = &port->pixel_shift;
    static const uint16_t row[2][12] = {
        u"像素变化合成", u"像素變化合成"
    };
    static const uint16_t back[2][4] = {u"返回", u"返回"};
    static const uint16_t empty[2][10] = {u"无可用帧", u"無可用影格"};
    static const uint16_t rescan[2][20] = {
        u"重新扫描 NEF", u"重新掃描 NEF"
    };
    static const uint16_t merge[2][24] = {
        u"合成 _MERGED.NEFX", u"合成 _MERGED.NEFX"
    };
    const uint16_t *out = back[li];
    uint16_t *buffer = 0;
    uint32_t cap = 0u;
    uint32_t pos = 0u;
    switch (id) {
    case FX_Z63_PIXEL_TEXT_ROW:
    case FX_Z63_PIXEL_TEXT_TITLE:
        out = row[li];
        break;
    case FX_Z63_PIXEL_TEXT_SIZE:
        buffer = state->size_text;
        cap = (uint32_t)(sizeof(state->size_text) / sizeof(state->size_text[0]));
        pos = append_u16(buffer, cap, 0u, li ? u"每組張數: " : u"每组张数: ");
        (void)append_u32(buffer, cap, pos, fx_z63_pixel_shift_size(port));
        out = buffer;
        break;
    case FX_Z63_PIXEL_TEXT_SELECT:
        buffer = state->select_text;
        cap = (uint32_t)(sizeof(state->select_text) / sizeof(state->select_text[0]));
        pos = append_u16(buffer, cap, 0u, li ? u"瀏覽/勾選影格 (" : u"浏览/勾选帧 (");
        pos = append_u32(buffer, cap, pos, fx_z63_pixel_shift_selected(port));
        pos = append_u16(buffer, cap, pos, u"/");
        pos = append_u32(buffer, cap, pos, state->frame_count);
        (void)append_u16(buffer, cap, pos, u")");
        out = buffer;
        break;
    case FX_Z63_PIXEL_TEXT_RESCAN:
        out = rescan[li];
        break;
    case FX_Z63_PIXEL_TEXT_MERGE:
        out = merge[li];
        break;
    case FX_Z63_PIXEL_TEXT_PSM_NEWEST:
        out = fx_z63_psmerge_running() ? (li ? u"合成中, 按 OK 取消" : u"合成中, 按 OK 取消")
                                       : (li ? u"合成最新一組" : u"合成最新一组");
        break;
    case FX_Z63_PIXEL_TEXT_PSM_ALL:
        out = fx_z63_psmerge_running() ? (li ? u"合成中, 按 OK 取消" : u"合成中, 按 OK 取消")
                                       : (li ? u"合成全部未合成的組" : u"合成全部未合成的组");
        break;
    case FX_Z63_PIXEL_TEXT_STATUS: {
        buffer = state->status_text;
        cap = (uint32_t)(sizeof(state->status_text) / sizeof(state->status_text[0]));
        /* the built-in merge engine's own line (progress, result) once it has one */
        if (fx_z63_psmerge_status(buffer, cap)) {
            out = buffer;
            break;
        }
        uint32_t merge_state = atomic_load_explicit(&state->merge_state, memory_order_acquire);
        if (merge_state == FX_Z63_PIXEL_MERGE_DONE)
            pos = append_u16(buffer, cap, 0u, li ? u"狀態: 合成完成" : u"状态: 合成完成");
        else if (merge_state == FX_Z63_PIXEL_MERGE_CANCELLED)
            pos = append_u16(buffer, cap, 0u, li ? u"狀態: 已取消" : u"状态: 已取消");
        else if (merge_state == FX_Z63_PIXEL_MERGE_FAILED)
            pos = append_u16(buffer, cap, 0u, li ? u"狀態: 合成失敗" : u"状态: 合成失败");
        else if (!state->runner)
            pos = append_u16(buffer, cap, 0u,
                             li ? u"狀態: 缺少 RAW 解碼後端" : u"状态: 缺少 RAW 解码后端");
        else {
            pos = append_u16(buffer, cap, 0u, li ? u"已選 " : u"已选 ");
            pos = append_u32(buffer, cap, pos, fx_z63_pixel_shift_selected(port));
            (void)append_u16(buffer, cap, pos, u"/");
        }
        out = buffer;
        break;
    }
    case FX_Z63_PIXEL_TEXT_BACK:
        out = back[li];
        break;
    case FX_Z63_PIXEL_TEXT_EMPTY:
        out = empty[li];
        break;
    default:
        if (id >= (int32_t)FX_Z63_PIXEL_TEXT_FRAME_BASE) {
            uint32_t index = (uint32_t)id - FX_Z63_PIXEL_TEXT_FRAME_BASE;
            if (index >= FX_Z63_PIXEL_MAX_FRAMES)
                return 0;
            buffer = state->frame_text[index];
            cap = (uint32_t)(sizeof(state->frame_text[index]) /
                             sizeof(state->frame_text[index][0]));
            if (index >= state->frame_count) {
                (void)append_u16(buffer, cap, 0u, li ? u"空" : u"空");
            } else {
                uint32_t selected = atomic_load_explicit(&state->selected_mask,
                                                         memory_order_acquire);
                pos = append_u16(buffer, cap, 0u,
                                 (selected & (UINT32_C(1) << index)) ? u"✓ " : u"  ");
                (void)append_ascii(buffer, cap, pos, base_name(state->frames[index].path), 56u);
            }
            out = buffer;
        }
        break;
    }
    uint32_t length = 0u;
    while (out[length])
        ++length;
    *text = out;
    *bytes = length * (uint32_t)sizeof(uint16_t);
    return 1;
}
