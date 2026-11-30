#pragma once

#include <stdint.h>

#include "tusb.h"

#ifdef __cplusplus
extern "C" {
#endif

extern tusb_desc_device_t const desc_bridge_device;
extern char const *desc_bridge_strings[];

extern uint8_t const desc_bridge_hs_configuration[];
extern uint8_t const desc_bridge_fs_configuration[];

#ifdef __cplusplus
}
#endif
