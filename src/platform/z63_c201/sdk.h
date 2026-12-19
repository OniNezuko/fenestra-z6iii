#ifndef FENESTRA_Z63_SDK_H
#define FENESTRA_Z63_SDK_H

#include "fenestra_platform.h"

/* Collaborator hook & native capability unlock (authorized 2026-12-19 03:12).
 * Hard red line remains enforced: no Flash write, flashing, or NVM write. */
#define FX_Z63_SDK_CAPS (FX_SDK_QUERY | FX_SDK_MEMORY | FX_SDK_MENU | FX_SDK_BINDING | FX_SDK_FILES | FX_SDK_NATIVE)
const FxPlatform *fx_z63_sdk_platform(void);

#endif
