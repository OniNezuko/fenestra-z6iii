#ifndef Z63_EXTENSION_GATE_H
#define Z63_EXTENSION_GATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_GATE_MAX_FEATURES 32u

#define Z63_EXT_FLAG_UI_ROW              (1u << 0)
#define Z63_EXT_FLAG_DEFAULT_ON          (1u << 1)
/* Keep the catalog slot for GATE.CFG bit stability, but never arm or show it. */
#define Z63_EXT_FLAG_HIDDEN              (1u << 2)

enum z63_native_menu_area {
    Z63_MENU_AREA_NONE = 0,
    Z63_MENU_AREA_PHOTO = 1,
    Z63_MENU_AREA_VIDEO = 2,
    Z63_MENU_AREA_DISPLAY = 3,
    Z63_MENU_AREA_AF = 4,
    Z63_MENU_AREA_SHOOTING = 5,
    Z63_MENU_AREA_SETUP = 6
};

enum z63_feature_category {
    Z63_CATEGORY_NONE = 0,
    Z63_CATEGORY_PHOTO = 1,
    Z63_CATEGORY_VIDEO = 2,
    Z63_CATEGORY_FOCUS = 3,
    Z63_CATEGORY_SYSTEM = 4
};

enum z63_extension_kind {
    Z63_EXT_KIND_PROVIDER = 1,
    Z63_EXT_KIND_OVERLAY = 2,
    Z63_EXT_KIND_DIAGNOSTIC = 3,
    Z63_EXT_KIND_FONT = 4,
    Z63_EXT_KIND_STATUS = 5
};

enum z63_gate_result {
    Z63_GATE_OK = 0,
    Z63_GATE_ERR_INVALID = -1,
    Z63_GATE_ERR_DUPLICATE = -2,
    Z63_GATE_ERR_FULL = -3,
    Z63_GATE_ERR_NOT_FOUND = -4,
    Z63_GATE_ERR_MENU = -5,
    Z63_GATE_ERR_ARM = -6,
    Z63_GATE_ERR_ROLLBACK = -7,
    Z63_GATE_ERR_STORE = -8,
    Z63_GATE_ERR_GATED = -9,
    Z63_GATE_ERR_STATE = -10
};

/*
 * A stable descriptor for one extension. Strings are static storage owned by
 * the caller. native_location is the semantic Nikon menu route; the Port
 * resolves that route to verified C2.01 page/row/event records.
 */
typedef struct z63_extension_desc {
    uint32_t id_code;
    const char *id;
    const char *provider;
    const char *native_location;
    uint32_t kind;
    uint32_t flags;
    uint32_t native_area;
    uint32_t native_page;
    int32_t native_order;
    uint32_t row_id;
    uint32_t text_id;
    uint32_t control_id;
    uint32_t category;
} z63_extension_desc_t;

/*
 * Port hooks. feature_arm makes routes/native rows usable without forcing a
 * feature's saved value on. feature_rollback always forces stock behavior.
 * feature_reset is called only by an explicit factory restore, after rollback.
 */
typedef struct z63_extension_port_ops {
    void *ctx;
    int (*feature_arm)(void *ctx, const z63_extension_desc_t *desc);
    int (*feature_rollback)(void *ctx, const z63_extension_desc_t *desc);
    int (*feature_reset)(void *ctx, const z63_extension_desc_t *desc);
    int (*menu_register)(void *ctx, const z63_extension_desc_t *desc,
                         void **out_handle);
    int (*menu_show)(void *ctx, void *handle, int visible);
    int (*menu_unregister)(void *ctx, void *handle);
    int (*menu_event)(void *ctx, void *handle, uint32_t event, uint32_t value);
    int (*state_load)(void *ctx, int *out_master_on, uint32_t *out_enabled_mask);
    int (*state_save)(void *ctx, int master_on, uint32_t enabled_mask);
} z63_extension_port_ops_t;

typedef struct z63_extension_entry {
    z63_extension_desc_t desc;
    void *row_handle;
    uint8_t registered;
    uint8_t armed;
    uint8_t row_bound;
    uint8_t row_visible;
    int last_arm_result;
    int last_rollback_result;
    int last_row_result;
} z63_extension_entry_t;

/*
 * Single-threaded state machine. The Port serializes gate calls on its UI /
 * worker boundary and supplies all hardware/menu side effects through ops.
 */
typedef struct z63_extension_gate {
    z63_extension_port_ops_t port;
    z63_extension_entry_t entries[Z63_GATE_MAX_FEATURES];
    uint32_t count;
    uint32_t enabled_mask;
    uint32_t armed_mask;
    uint32_t failed_arm_mask;
    uint32_t failed_rollback_mask;
    uint32_t failed_row_mask;
    int master_on;
    int default_master_on;
    int initialized;
    int booted;
    int last_result;
} z63_extension_gate_t;

int z63_extension_gate_init(z63_extension_gate_t *gate,
                            const z63_extension_port_ops_t *port,
                            int default_master_on);

int z63_extension_gate_register(z63_extension_gate_t *gate,
                                const z63_extension_desc_t *desc);

int z63_extension_gate_boot(z63_extension_gate_t *gate);
int z63_extension_gate_set_master(z63_extension_gate_t *gate, int on);
int z63_extension_gate_set_feature(z63_extension_gate_t *gate,
                                   uint32_t id_code, int on);
int z63_extension_gate_restore_factory(z63_extension_gate_t *gate);

/* Only visible rows belonging to an armed feature can reach the Port. */
int z63_extension_gate_dispatch(z63_extension_gate_t *gate, void *row_handle,
                                uint32_t event, uint32_t value);

/* Direct provider routes must check this in addition to native row dispatch. */
int z63_extension_gate_feature_allowed(const z63_extension_gate_t *gate,
                                       const char *id);
int z63_extension_gate_feature_enabled(const z63_extension_gate_t *gate,
                                       uint32_t id_code);

#ifdef __cplusplus
}
#endif

#endif /* Z63_EXTENSION_GATE_H */
