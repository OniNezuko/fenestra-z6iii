#define FX_Z63_NRAW_HOST 1
#include "../src/platform/z63_c201/port.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>

static FxZ63PortState host_port;
static uint32_t host_stock_index;
static uint32_t host_stock_max;
static uintptr_t host_original;
static int host_original_untouched;
static int host_reenter;
static int host_reenter_failed;
static int host_skip_store;
static FxZ63RecordSession host_record;
uint32_t fx_test_z63_movie_state;

FxZ63PortState *fx_z63_port_state(void) { return &host_port; }
FxZ63RecordSession *fx_z63_record_session_state(void) { return &host_record; }
uint64_t fx_z63_nraw_host_stock(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3,
                                uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7) {
    if (a0) memcpy(&host_stock_index, (const void *)(uintptr_t)(a0 + 0xb8u), sizeof(host_stock_index));
    if (host_stock_index > host_stock_max) host_stock_max = host_stock_index;
    /* The caller's request must never carry the lowered index, even while a
     * stock call is in flight. */
    if (host_original &&
        *(const uint32_t *)(const void *)(host_original + 0xb8u) == 8u)
        ++host_original_untouched;
    if (a0) {
        if (host_skip_store) {
            /* Emulate a concurrent call writing the caller's +0x88 and stock
             * returning without producing one: the gate must not replay its
             * snapshot over that fresher value. */
            const uint32_t fresh = UINT32_C(0xabcd);
            memcpy((void *)(host_original + 0x88u), &fresh, sizeof(fresh));
        } else {
            const uint32_t produced = host_stock_index * 1000u;
            memcpy((void *)(uintptr_t)(a0 + 0x88u), &produced, sizeof(produced));
        }
    }
    if (host_reenter) {
        /* Re-enter the gate on the same request while the outer stock call is
         * still running: it must build its own copy, return the caller's
         * pointer and leave the original index alone. */
        host_reenter = 0;
        if (fx_z63_nraw_budget((uint64_t)host_original, a1, a2, a3, a4, a5, a6, a7) !=
            (uint64_t)host_original)
            host_reenter_failed = 1;
    }
    (void)a0; (void)a1; (void)a2; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7;
    return a0; /* stock returns x0 */
}
void *fx_memset(void *dst, int value, size_t bytes) { return memset(dst, value, bytes); }
void *fx_memcpy(void *dst, const void *src, size_t bytes) { return memcpy(dst, src, bytes); }

int main(void) {
    const uint32_t open6k = UINT32_C(6060) | (UINT32_C(4040) << 16);
    const uint32_t uhd = UINT32_C(3840) | (UINT32_C(2160) << 16);
    int capped = 0;

    assert(fx_z63_nraw_bytes(8u, open6k) == UINT32_C(7650816));
    assert(fx_z63_nraw_bytes(1u, open6k) == UINT32_C(6120960));
    assert(fx_z63_nraw_bytes(9u, open6k) == 0u);

    assert(fx_z63_nraw_plan(10u, open6k, 8u, FX_Z63_NRAW_HIGH, &capped) == 1u);
    assert(capped == 1);
    assert(fx_z63_nraw_plan(10u, open6k, 2u, FX_Z63_NRAW_HIGH, &capped) == 1u);
    assert(capped == 1);
    assert(fx_z63_nraw_plan(10u, open6k, 2u, FX_Z63_NRAW_FINE, &capped) == 1u);
    assert(capped == 0);
    assert(fx_z63_nraw_plan(10u, open6k, 7u, FX_Z63_NRAW_BASIC, &capped) == 0u);
    assert(capped == 0);
    assert(fx_z63_nraw_plan(10u, uhd, 2u, FX_Z63_NRAW_HIGH, &capped) == 2u);
    assert(capped == 0);
    assert(fx_z63_nraw_plan(3u, open6k, 8u, FX_Z63_NRAW_HIGH, &capped) == 8u);
    assert(capped == 0);
    assert(fx_z63_nraw_plan(10u, open6k, 8u, FX_Z63_NRAW_NONE, &capped) == 8u);
    assert(capped == 0);
    assert(fx_z63_nraw_menu_plan(10u, uhd, FX_Z63_NRAW_HIGH, &capped) == 2u);
    assert(fx_z63_nraw_menu_plan(10u, uhd, FX_Z63_NRAW_FINE, &capped) == 1u);
    assert(fx_z63_nraw_menu_plan(10u, uhd, FX_Z63_NRAW_NORMAL, &capped) == 7u);
    assert(fx_z63_nraw_menu_plan(10u, uhd, FX_Z63_NRAW_BASIC, &capped) == 0u);
    assert(fx_z63_nraw_menu_plan(10u, open6k, FX_Z63_NRAW_HIGH, &capped) == 1u);
    assert(capped == 1);
    assert(fx_z63_nraw_menu_plan(3u, uhd, FX_Z63_NRAW_FINE, &capped) == UINT32_MAX);
    assert(fx_z63_nraw_menu_plan(10u, 0u, FX_Z63_NRAW_FINE, &capped) == UINT32_MAX);

    memset(&host_port, 0, sizeof(host_port));
    fx_z63_nraw_init(&host_port.nraw);
    fx_z63_item51_init(&host_port.item51);
    atomic_store_explicit(&host_port.item51.master, FX_Z63_MASTER_ON, memory_order_release);
    FxPlatformOwner owner_a = {.owner = 0x61u, .generation = 1u, .capabilities = FX_SDK_BINDING};
    FxPlatformOwner owner_b = {.owner = 0x62u, .generation = 1u, .capabilities = FX_SDK_BINDING};
    const uint64_t token = UINT64_C(0x0061000100000001);
    const uint64_t other = UINT64_C(0x0062000100000001);
    const uint64_t token2 = UINT64_C(0x0061000200000001);
    const uint64_t token3 = UINT64_C(0x0061000300000001);
    uint64_t cookie = 0u;
    assert(fx_z63_nraw_resource(FX_RESOURCE_ATTACH, &owner_a, token, &cookie, 0, 0) == FX_OK);
    assert(cookie == token);
    uint64_t cookie_b = 0u;
    assert(fx_z63_nraw_resource(FX_RESOURCE_ATTACH, &owner_b, other, &cookie_b, 0, 0) == FX_BUSY);
    assert(cookie_b == 0u);
    assert(atomic_load(&host_port.nraw.bound) == 1u);
    assert(atomic_load(&host_port.nraw.owner) == owner_a.owner);
    assert(atomic_load(&host_port.nraw.lease) == token);
    uint64_t reopened = 0u;
    assert(fx_z63_nraw_resource(FX_RESOURCE_ATTACH, &owner_a, token2, &reopened, 0, 0) == FX_BUSY);
    assert(reopened == 0u);

    FxServiceRequest request;
    FxServiceReply reply;
    memset(&request, 0, sizeof(request));
    memset(&reply, 0, sizeof(reply));
    request.arg[2] = Z63_NRAW_SET;
    request.arg[3] = FX_Z63_NRAW_FINE;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_b, other, &cookie, &request, &reply) == FX_STALE);
    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_STATUS;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);
    assert(reply.bytes == sizeof(Z63NrawStatus));
    Z63NrawStatus status;
    memcpy(&status, reply.data, sizeof(status));
    assert(status.tier == FX_Z63_NRAW_FINE);
    assert(status.owner == owner_a.owner);
    assert(status.bound == 1u);

    uint8_t request_buffer[0x100];
    memset(request_buffer, 0, sizeof(request_buffer));
    *(uint32_t *)(void *)(request_buffer + 0x00) = 10u;
    *(uint32_t *)(void *)(request_buffer + 0x10) = 6u;
    *(uint16_t *)(void *)(request_buffer + 0x1a) = 6060u;
    *(uint16_t *)(void *)(request_buffer + 0x1c) = 4040u;
    *(uint64_t *)(void *)(request_buffer + 0x30) = UINT64_C(0xa10000000);
    *(uint32_t *)(void *)(request_buffer + 0xb8) = 8u;
    host_original = (uintptr_t)request_buffer;
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 1u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(atomic_load(&host_port.nraw.last_index) == 1u);
    assert(atomic_load(&host_port.nraw.source_index) == 8u);
    assert(atomic_load(&host_port.nraw.last_bytes) == UINT32_C(6120960));
    assert(atomic_load(&host_port.nraw.capped) == 1u);
    assert(atomic_load(&host_port.nraw.gate_copies) == 1u);
    assert(host_original_untouched == 1);
    assert(*(uint32_t *)(void *)(request_buffer + 0x88) == 1000u);

    /* Another task holds the ownership lock: the active tier must still cap. */
    assert(atomic_exchange(&host_port.nraw.lock, 1u) == 0u);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    atomic_store(&host_port.nraw.lock, 0u);
    assert(host_stock_index == 1u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(atomic_load(&host_port.nraw.gate_copies) == 2u);

    /* Re-enter the gate on the same request inside the first stock call. */
    host_stock_max = 0u;
    host_original_untouched = 0;
    host_reenter = 1;
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_reenter_failed == 0);
    assert(host_stock_max == 1u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(host_original_untouched == 2);
    assert(atomic_load(&host_port.nraw.gate_copies) == 4u);

    /* Stock returns without writing +0x88: the caller's fresher value wins. */
    *(uint32_t *)(void *)(request_buffer + 0x88) = 0u;
    host_skip_store = 1;
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    host_skip_store = 0;
    assert(*(uint32_t *)(void *)(request_buffer + 0x88) == UINT32_C(0xabcd));
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(atomic_load(&host_port.nraw.gate_copies) == 5u);

    /* 4K is not an open-gate geometry: only the tier mapping applies there. */
    uint8_t uhd_buffer[0x100];
    memset(uhd_buffer, 0, sizeof(uhd_buffer));
    *(uint32_t *)(void *)(uhd_buffer + 0x00) = 10u;
    *(uint16_t *)(void *)(uhd_buffer + 0x1a) = 3840u;
    *(uint16_t *)(void *)(uhd_buffer + 0x1c) = 2160u;
    *(uint64_t *)(void *)(uhd_buffer + 0x30) = UINT64_C(0xa10000000);
    *(uint32_t *)(void *)(uhd_buffer + 0xb8) = 3u;
    assert(fx_z63_nraw_budget((uintptr_t)uhd_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)uhd_buffer);
    assert(host_stock_index == 3u);
    assert(*(uint32_t *)(void *)(uhd_buffer + 0xb8) == 3u);
    assert(atomic_load(&host_port.nraw.capped) == 0u);
    assert(atomic_load(&host_port.nraw.gate_copies) == 5u); /* no lowering: no copy */

    /* High keeps index 2 at 4K and caps open gate 6060x4040 to index 1. */
    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_SET;
    request.arg[3] = FX_Z63_NRAW_HIGH;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);
    *(uint32_t *)(void *)(uhd_buffer + 0xb8) = 2u;
    assert(fx_z63_nraw_budget((uintptr_t)uhd_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)uhd_buffer);
    assert(host_stock_index == 2u);
    assert(*(uint32_t *)(void *)(uhd_buffer + 0xb8) == 2u);
    assert(atomic_load(&host_port.nraw.capped) == 0u);
    *(uint32_t *)(void *)(request_buffer + 0xb8) = 8u;
    assert(atomic_exchange(&host_port.nraw.lock, 1u) == 0u);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    atomic_store(&host_port.nraw.lock, 0u);
    assert(host_stock_index == 1u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(atomic_load(&host_port.nraw.capped) == 1u);
    assert(atomic_load(&host_port.nraw.gate_copies) == 6u);

    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_SET;
    request.arg[3] = FX_Z63_NRAW_FINE;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);

    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_CLEAR;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);
    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_STATUS;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_a, token, &cookie, &request, &reply) == FX_OK);
    memcpy(&status, reply.data, sizeof(status));
    assert(status.tier == FX_Z63_NRAW_NONE);

    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) == (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 8u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    memset(request_buffer, 0, sizeof(request_buffer));
    *(uint32_t *)(void *)(request_buffer + 0xb8) = 8u;
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) == (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 8u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);

    assert(fx_z63_nraw_resource(FX_RESOURCE_DETACH, &owner_a, token, &cookie, 0, 0) == FX_OK);
    assert(cookie == 0u);
    assert(atomic_load(&host_port.nraw.bound) == 0u);
    assert(fx_z63_nraw_resource(FX_RESOURCE_DETACH, &owner_a, token, &cookie, 0, 0) == FX_STALE);

    assert(fx_z63_nraw_resource(FX_RESOURCE_ATTACH, &owner_b, other, &cookie_b, 0, 0) == FX_OK);
    assert(cookie_b == other);
    memset(&request, 0, sizeof(request));
    request.arg[2] = Z63_NRAW_SET;
    request.arg[3] = FX_Z63_NRAW_FINE;
    assert(fx_z63_nraw_resource(FX_RESOURCE_CALL, &owner_b, other, &cookie_b, &request, &reply) == FX_OK);
    memset(request_buffer, 0, sizeof(request_buffer));
    *(uint32_t *)(void *)(request_buffer + 0x00) = 10u;
    *(uint32_t *)(void *)(request_buffer + 0x10) = 6u;
    *(uint16_t *)(void *)(request_buffer + 0x1a) = 6060u;
    *(uint16_t *)(void *)(request_buffer + 0x1c) = 4040u;
    *(uint64_t *)(void *)(request_buffer + 0x30) = UINT64_C(0xa10000000);
    *(uint32_t *)(void *)(request_buffer + 0xb8) = 8u;
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) == (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 1u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 8u);
    assert(fx_z63_nraw_resource(FX_RESOURCE_PANIC, &owner_a, token, &cookie_b, 0, 0) == FX_STALE);
    assert(fx_z63_nraw_resource(FX_RESOURCE_PANIC, &owner_b, other, &cookie_b, 0, 0) == FX_OK);
    assert(cookie_b == other);
    assert(atomic_load(&host_port.nraw.bound) == 0u);
    assert(atomic_load(&host_port.nraw.tier) == FX_Z63_NRAW_NONE);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) == (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 8u);
    assert(fx_z63_nraw_resource(FX_RESOURCE_DETACH, &owner_b, other, &cookie_b, 0, 0) == FX_OK);
    assert(cookie_b == 0u);
    assert(fx_z63_nraw_resource(FX_RESOURCE_DETACH, &owner_b, other, &cookie_b, 0, 0) == FX_STALE);

    cookie = 0u;
    assert(fx_z63_nraw_resource(FX_RESOURCE_ATTACH, &owner_a, token3, &cookie, 0, 0) == FX_OK);
    assert(fx_z63_nraw_resource(FX_RESOURCE_DETACH, &owner_a, token3, &cookie, 0, 0) == FX_OK);

    /* The native-menu path selects an absolute factor and the Fenestra master
     * switch restores stock without clearing the remembered selection. */
    memset(request_buffer, 0, sizeof(request_buffer));
    *(uint32_t *)(void *)(request_buffer + 0x00) = 10u;
    *(uint16_t *)(void *)(request_buffer + 0x1a) = 3840u;
    *(uint16_t *)(void *)(request_buffer + 0x1c) = 2160u;
    *(uint64_t *)(void *)(request_buffer + 0x30) = UINT64_C(0xa10000000);
    *(uint32_t *)(void *)(request_buffer + 0xb8) = 2u;
    atomic_store_explicit(&host_port.item51.master, FX_Z63_MASTER_OFF, memory_order_release);
    assert(fx_z63_item51_select_nraw(&host_port, FX_Z63_NRAW_NORMAL) == 0);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 2u);
    atomic_store_explicit(&host_port.item51.master, FX_Z63_MASTER_ON, memory_order_release);
    assert(fx_z63_item51_select_nraw(&host_port, FX_Z63_NRAW_NORMAL) == 1);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 7u);
    assert(*(uint32_t *)(void *)(request_buffer + 0xb8) == 2u);
    assert(fx_z63_item51_select_nraw(&host_port, FX_Z63_NRAW_BASIC) == 1);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 0u);
    atomic_store_explicit(&host_port.item51.master, FX_Z63_MASTER_OFF, memory_order_release);
    assert(fx_z63_nraw_budget((uintptr_t)request_buffer, 0, 0, 0, 0, 0, 0, 0) ==
           (uint64_t)(uintptr_t)request_buffer);
    assert(host_stock_index == 2u);
    return 0;
}
