#include "z63_extension_gate.h"

static int text_equal(const char *a, const char *b)
{
    if (!a || !b) {
        return 0;
    }
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static void zero_bytes(void *dst, uint32_t bytes)
{
    uint8_t *p = (uint8_t *)dst;
    for (uint32_t i = 0u; i < bytes; ++i) {
        p[i] = 0u;
    }
}

static int note_error(z63_extension_gate_t *gate, int error)
{
    if (gate->last_result == 0 && error < 0) {
        gate->last_result = error;
    }
    return error;
}

static uint32_t feature_bit(uint32_t index)
{
    return UINT32_C(1) << index;
}

static uint32_t registered_mask(const z63_extension_gate_t *gate)
{
    return gate->count >= 32u ? UINT32_MAX
                              : ((UINT32_C(1) << gate->count) - 1u);
}

static int find_code(const z63_extension_gate_t *gate, uint32_t id_code)
{
    for (uint32_t i = 0u; i < gate->count; ++i) {
        if (gate->entries[i].registered &&
            gate->entries[i].desc.id_code == id_code) {
            return (int)i;
        }
    }
    return -1;
}

static int valid_desc(const z63_extension_desc_t *desc)
{
    if (!desc || !desc->id || !desc->id[0] || desc->kind == 0u) {
        return 0;
    }
    if ((desc->flags & Z63_EXT_FLAG_UI_ROW) != 0u) {
        if (desc->native_area <= Z63_MENU_AREA_NONE ||
            desc->row_id == 0u || desc->control_id == 0u ||
            !desc->native_location || !desc->native_location[0]) {
            return 0;
        }
    }
    return 1;
}

static int conflicts_with(const z63_extension_entry_t *entry,
                          const z63_extension_desc_t *desc)
{
    if (text_equal(entry->desc.id, desc->id)) {
        return 1;
    }
    return 0;
}

static int row_conflicts_with(const z63_extension_entry_t *entry,
                              const z63_extension_desc_t *desc)
{
    if ((entry->desc.flags & Z63_EXT_FLAG_UI_ROW) == 0u ||
        (desc->flags & Z63_EXT_FLAG_UI_ROW) == 0u) {
        return 0;
    }
    if (entry->desc.native_area != desc->native_area ||
        entry->desc.native_page != desc->native_page) {
        return 0;
    }
    if (entry->desc.native_order == desc->native_order ||
        entry->desc.row_id == desc->row_id ||
        entry->desc.control_id == desc->control_id) {
        return 1;
    }
    return 0;
}

static int cleanup_row(z63_extension_gate_t *gate, uint32_t index)
{
    z63_extension_entry_t *entry = &gate->entries[index];
    int result = 0;

    if (!entry->row_bound) {
        entry->row_visible = 0u;
        return 0;
    }
    if (!gate->port.menu_show || !gate->port.menu_unregister) {
        entry->last_row_result = Z63_GATE_ERR_MENU;
        gate->failed_row_mask |= feature_bit(index);
        return note_error(gate, Z63_GATE_ERR_MENU);
    }
    if (gate->port.menu_show(gate->port.ctx, entry->row_handle, 0) < 0) {
        result = Z63_GATE_ERR_MENU;
    }
    if (gate->port.menu_unregister(gate->port.ctx, entry->row_handle) < 0) {
        result = Z63_GATE_ERR_MENU;
    } else {
        entry->row_bound = 0u;
        entry->row_visible = 0u;
        entry->row_handle = 0;
    }
    entry->last_row_result = result;
    if (result < 0) {
        gate->failed_row_mask |= feature_bit(index);
        return note_error(gate, result);
    }
    return 0;
}

static int bind_row(z63_extension_gate_t *gate, uint32_t index)
{
    z63_extension_entry_t *entry = &gate->entries[index];
    void *handle = 0;
    int result;

    if ((entry->desc.flags & Z63_EXT_FLAG_HIDDEN) != 0u ||
        (entry->desc.flags & Z63_EXT_FLAG_UI_ROW) == 0u) {
        return 0;
    }
    if (!gate->port.menu_register || !gate->port.menu_show) {
        entry->last_row_result = Z63_GATE_ERR_MENU;
        gate->failed_row_mask |= feature_bit(index);
        return note_error(gate, entry->last_row_result);
    }
    if (entry->row_bound) {
        result = cleanup_row(gate, index);
        if (result < 0) {
            return result;
        }
    }
    result = gate->port.menu_register(gate->port.ctx, &entry->desc, &handle);
    if (result < 0 || !handle) {
        entry->last_row_result = Z63_GATE_ERR_MENU;
        gate->failed_row_mask |= feature_bit(index);
        return note_error(gate, entry->last_row_result);
    }
    entry->row_handle = handle;
    entry->row_bound = 1u;
    entry->row_visible = 0u;
    result = gate->port.menu_show(gate->port.ctx, handle, 1);
    if (result < 0) {
        gate->failed_row_mask |= feature_bit(index);
        (void)cleanup_row(gate, index);
        entry->last_row_result = Z63_GATE_ERR_MENU;
        return note_error(gate, entry->last_row_result);
    }
    entry->row_visible = 1u;
    entry->last_row_result = 0;
    return 0;
}

static int arm_entry(z63_extension_gate_t *gate, uint32_t index)
{
    z63_extension_entry_t *entry = &gate->entries[index];
    if ((entry->desc.flags & Z63_EXT_FLAG_HIDDEN) != 0u) {
        entry->last_arm_result = Z63_GATE_OK;
        entry->armed = 0u;
        gate->armed_mask &= ~feature_bit(index);
        return 0;
    }
    int result = gate->port.feature_arm(gate->port.ctx, &entry->desc);

    entry->last_arm_result = result;
    if (result < 0) {
        int rollback = gate->port.feature_rollback(gate->port.ctx, &entry->desc);
        entry->last_rollback_result = rollback;
        if (rollback < 0) {
            gate->failed_rollback_mask |= feature_bit(index);
            note_error(gate, Z63_GATE_ERR_ROLLBACK);
        }
        entry->armed = 0u;
        gate->armed_mask &= ~feature_bit(index);
        gate->failed_arm_mask |= feature_bit(index);
        (void)cleanup_row(gate, index);
        return note_error(gate, Z63_GATE_ERR_ARM);
    }
    entry->armed = 1u;
    gate->armed_mask |= feature_bit(index);
    return bind_row(gate, index);
}

static int disable_entry(z63_extension_gate_t *gate, uint32_t index)
{
    z63_extension_entry_t *entry = &gate->entries[index];
    int result = 0;

    (void)cleanup_row(gate, index);
    if (entry->armed) {
        int rolled = gate->port.feature_rollback(gate->port.ctx, &entry->desc);
        entry->last_rollback_result = rolled;
        if (rolled < 0) {
            gate->failed_rollback_mask |= feature_bit(index);
            note_error(gate, Z63_GATE_ERR_ROLLBACK);
            result = Z63_GATE_ERR_ROLLBACK;
        }
    }
    entry->armed = 0u;
    gate->armed_mask &= ~feature_bit(index);
    return result;
}

static int save_state(z63_extension_gate_t *gate)
{
    int result;
    if (!gate->port.state_save) {
        return note_error(gate, Z63_GATE_ERR_STORE);
    }
    result = gate->port.state_save(gate->port.ctx, gate->master_on,
                                   gate->enabled_mask);
    if (result < 0) {
        return note_error(gate, Z63_GATE_ERR_STORE);
    }
    return 0;
}

static int apply_master(z63_extension_gate_t *gate, int on)
{
    gate->last_result = 0;
    gate->failed_arm_mask = 0u;
    gate->failed_rollback_mask = 0u;
    gate->failed_row_mask = 0u;

    if (!on) {
        for (uint32_t i = gate->count; i-- > 0u;) {
            (void)cleanup_row(gate, i);
        }
        for (uint32_t i = gate->count; i-- > 0u;) {
            z63_extension_entry_t *entry = &gate->entries[i];
            int result = gate->port.feature_rollback(gate->port.ctx, &entry->desc);
            entry->last_rollback_result = result;
            if (result < 0) {
                gate->failed_rollback_mask |= feature_bit(i);
                note_error(gate, Z63_GATE_ERR_ROLLBACK);
            }
            entry->armed = 0u;
        }
        gate->armed_mask = 0u;
        gate->master_on = 0;
        (void)save_state(gate);
        return gate->last_result;
    }

    gate->master_on = 1;
    for (uint32_t i = 0u; i < gate->count; ++i) {
        if (!gate->entries[i].registered) {
            continue;
        }
        if ((gate->enabled_mask & feature_bit(i)) != 0u) {
            (void)arm_entry(gate, i);
        } else {
            (void)disable_entry(gate, i);
        }
    }
    (void)save_state(gate);
    return gate->last_result;
}

int z63_extension_gate_init(z63_extension_gate_t *gate,
                            const z63_extension_port_ops_t *port,
                            int default_master_on)
{
    if (!gate || !port || !port->feature_arm || !port->feature_rollback) {
        return Z63_GATE_ERR_INVALID;
    }
    zero_bytes(gate, (uint32_t)sizeof(*gate));
    gate->port = *port;
    gate->default_master_on = default_master_on ? 1 : 0;
    gate->master_on = gate->default_master_on;
    gate->initialized = 1;
    return Z63_GATE_OK;
}

int z63_extension_gate_register(z63_extension_gate_t *gate,
                                const z63_extension_desc_t *desc)
{
    if (!gate || !gate->initialized || !valid_desc(desc)) {
        return Z63_GATE_ERR_INVALID;
    }
    if (gate->count >= Z63_GATE_MAX_FEATURES) {
        return Z63_GATE_ERR_FULL;
    }
    for (uint32_t i = 0u; i < gate->count; ++i) {
        if (conflicts_with(&gate->entries[i], desc) ||
            row_conflicts_with(&gate->entries[i], desc)) {
            return Z63_GATE_ERR_DUPLICATE;
        }
    }

    uint32_t index = gate->count++;
    z63_extension_entry_t *entry = &gate->entries[index];
    zero_bytes(entry, (uint32_t)sizeof(*entry));
    entry->desc = *desc;
    entry->registered = 1u;
    gate->enabled_mask |= feature_bit(index);

    if (gate->booted) {
        gate->last_result = 0;
        if (gate->master_on && (gate->enabled_mask & feature_bit(index)) != 0u) {
            (void)arm_entry(gate, index);
        }
        (void)save_state(gate);
    }
    return (int)index;
}

int z63_extension_gate_boot(z63_extension_gate_t *gate)
{
    int master = 0;
    uint32_t enabled = 0u;
    int state_error = 0;
    int result;

    if (!gate || !gate->initialized) {
        return Z63_GATE_ERR_INVALID;
    }
    gate->last_result = 0;
    master = gate->default_master_on;
    enabled = gate->enabled_mask;
    if (gate->port.state_load) {
        result = gate->port.state_load(gate->port.ctx, &master, &enabled);
        if (result < 0) {
            master = 0;
            state_error = Z63_GATE_ERR_STATE;
            note_error(gate, state_error);
        } else if (result == 0) {
            master = gate->default_master_on;
            enabled = gate->enabled_mask;
        } else {
            gate->enabled_mask = enabled & registered_mask(gate);
        }
    }
    enabled = gate->enabled_mask;
    gate->booted = 1;
    (void)apply_master(gate, master != 0);
    if (state_error < 0) {
        note_error(gate, state_error);
    }
    return gate->last_result;
}

int z63_extension_gate_set_master(z63_extension_gate_t *gate, int on)
{
    if (!gate || !gate->initialized) {
        return Z63_GATE_ERR_INVALID;
    }
    gate->booted = 1;
    return apply_master(gate, on != 0);
}

int z63_extension_gate_set_feature(z63_extension_gate_t *gate,
                                   uint32_t id_code, int on)
{
    int index;
    int want = on ? 1 : 0;
    uint32_t bit;
    int result;

    if (!gate || !gate->initialized) {
        return Z63_GATE_ERR_INVALID;
    }
    if (!gate->master_on) {
        return Z63_GATE_ERR_GATED;
    }
    index = find_code(gate, id_code);
    if (index < 0) {
        return Z63_GATE_ERR_NOT_FOUND;
    }
    if ((gate->entries[index].desc.flags & Z63_EXT_FLAG_HIDDEN) != 0u) {
        return Z63_GATE_ERR_GATED;
    }
    bit = feature_bit((uint32_t)index);
    if (((gate->enabled_mask & bit) != 0u ? 1 : 0) == want) {
        return Z63_GATE_OK;
    }

    gate->last_result = 0;
    gate->failed_arm_mask &= ~bit;
    gate->failed_rollback_mask &= ~bit;
    gate->failed_row_mask &= ~bit;
    if (want) {
        gate->enabled_mask |= bit;
        result = arm_entry(gate, (uint32_t)index);
        if (result < 0) {
            gate->enabled_mask &= ~bit;
            (void)disable_entry(gate, (uint32_t)index);
        }
    } else {
        gate->enabled_mask &= ~bit;
        result = disable_entry(gate, (uint32_t)index);
    }
    (void)save_state(gate);
    return gate->last_result != 0 ? gate->last_result : result;
}

int z63_extension_gate_restore_factory(z63_extension_gate_t *gate)
{
    if (!gate || !gate->initialized) {
        return Z63_GATE_ERR_INVALID;
    }
    gate->last_result = 0;
    gate->failed_arm_mask = 0u;
    gate->failed_rollback_mask = 0u;
    gate->failed_row_mask = 0u;

    for (uint32_t i = gate->count; i-- > 0u;) {
        (void)cleanup_row(gate, i);
    }
    for (uint32_t i = gate->count; i-- > 0u;) {
        z63_extension_entry_t *entry = &gate->entries[i];
        int result = gate->port.feature_rollback(gate->port.ctx, &entry->desc);
        entry->last_rollback_result = result;
        if (result < 0) {
            gate->failed_rollback_mask |= feature_bit(i);
            note_error(gate, Z63_GATE_ERR_ROLLBACK);
        }
        if (gate->port.feature_reset) {
            result = gate->port.feature_reset(gate->port.ctx, &entry->desc);
            if (result < 0) {
                gate->failed_rollback_mask |= feature_bit(i);
                note_error(gate, Z63_GATE_ERR_ROLLBACK);
            }
        }
        entry->armed = 0u;
    }
    gate->armed_mask = 0u;
    gate->enabled_mask = registered_mask(gate);
    gate->master_on = 0;
    gate->booted = 1;
    (void)save_state(gate);
    return gate->last_result;
}

int z63_extension_gate_dispatch(z63_extension_gate_t *gate, void *row_handle,
                                uint32_t event, uint32_t value)
{
    if (!gate || !gate->initialized || !row_handle) {
        return Z63_GATE_ERR_INVALID;
    }
    if (!gate->master_on) {
        return Z63_GATE_ERR_GATED;
    }
    for (uint32_t i = 0u; i < gate->count; ++i) {
        z63_extension_entry_t *entry = &gate->entries[i];
        if (entry->row_bound && entry->row_visible &&
            entry->row_handle == row_handle && entry->armed) {
            if (!gate->port.menu_event) {
                return Z63_GATE_ERR_MENU;
            }
            return gate->port.menu_event(gate->port.ctx, row_handle, event, value);
        }
    }
    return Z63_GATE_ERR_GATED;
}

int z63_extension_gate_feature_allowed(const z63_extension_gate_t *gate,
                                       const char *id)
{
    if (!gate || !gate->initialized || !gate->master_on || !id) {
        return 0;
    }
    for (uint32_t i = 0u; i < gate->count; ++i) {
        const z63_extension_entry_t *entry = &gate->entries[i];
        if (entry->registered && entry->armed &&
            (entry->desc.flags & Z63_EXT_FLAG_HIDDEN) == 0u &&
            text_equal(entry->desc.id, id)) {
            return 1;
        }
    }
    return 0;
}

int z63_extension_gate_feature_enabled(const z63_extension_gate_t *gate,
                                       uint32_t id_code)
{
    int index;
    if (!gate || !gate->initialized || !gate->master_on) {
        return 0;
    }
    index = find_code(gate, id_code);
    if (index < 0) {
        return 0;
    }
    if ((gate->entries[index].desc.flags & Z63_EXT_FLAG_HIDDEN) != 0u) {
        return 0;
    }
    return (gate->enabled_mask & feature_bit((uint32_t)index)) != 0u ? 1 : 0;
}
