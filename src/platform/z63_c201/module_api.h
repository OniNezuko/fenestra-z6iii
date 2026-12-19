#ifndef FX_Z63_MODULE_API_H
#define FX_Z63_MODULE_API_H
#include "fenestra.h"
#include "fenestra_z63_module.h"
#include <stdint.h>

int64_t fx_z63_code_patch(uint64_t owner, uint64_t address, const uint32_t *words, uint64_t count,
                          const uint32_t *expected, uint64_t flags);
int64_t fx_z63_code_release(uint64_t owner);
int64_t fx_z63_module_rows(uint64_t owner, FxZ63ModuleRows *rows);
uint64_t fx_z63_ui_ready(void);
void fx_z63_ui_set_ready(void);

/* Port side: drop everything an owner holds (rows hidden, text words written
 * back). Safe to call repeatedly. */
void fx_z63_module_release(uint32_t owner);
/* Menu side. */
uint32_t fx_z63_module_rows_count(void);
uint32_t fx_z63_module_owners(uint32_t first[FX_Z63_MODULE_ROW_OWNERS], uint32_t count[FX_Z63_MODULE_ROW_OWNERS]);
int fx_z63_module_title(uint32_t k, uint16_t *out, uint32_t chars);
uint32_t fx_z63_module_rows_generation(void);
int fx_z63_module_row_text(uint32_t row, uint16_t *out, uint32_t chars);
void fx_z63_module_row_press(uint32_t row);

/* Port built-in features (owner FX_Z63_PORT_OWNER, never a module's id):
 * write into a kept cave page (0x416f6000..0x41800000, one page per call),
 * patch one text word expected to hold `expect`, and put it back. */
#define FX_Z63_PORT_OWNER (UINT32_MAX - 1u)
FxResult fx_z63_port_cave_write(uint64_t address, const void *data, uint32_t bytes);
FxResult fx_z63_port_text_word(uint64_t address, uint32_t expect, uint32_t want);
void fx_z63_port_text_restore(uint64_t address);
/* For a built-in feature whose core writes code itself (the handheld guide):
 * `count` words at `address`, all inside one 64-byte line. In the cave they
 * are written as they are; in firmware text each word is recorded the first
 * time it changes and its slot is freed when it is written back to the
 * recorded original. FX_OK or a negative FxResult. */
FxResult fx_z63_port_patch(uint64_t address, const uint32_t *words, uint32_t count);

/* activation.c: 1 when `owner` names a published resident in LOADING/RUNNING. */
int fx_z63_resident_owner_live(uint32_t owner);
/* card_port_install.c: 1 when [address, address+bytes) touches a Port route site. */
int fx_card_port_route_overlaps(uintptr_t address, uint32_t bytes);
#endif
