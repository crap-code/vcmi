#pragma once

#include <stdbool.h>

#define VCMI_SWITCH_SAVE_DEVICE "save"

#ifdef __cplusplus
extern "C" {
#endif

// Mounts the title's save data (the launching user's, else the device's) as "save:/". False when running as an NRO or
// when it cannot be opened or created; the caller then keeps the SD card layout.
bool vcmiSwitchSaveMount(void);

// Commits pending writes to the save data (no-op when not mounted).
void vcmiSwitchSaveCommit(void);

#ifdef __cplusplus
}
#endif
