#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Writes the application's thread count and limit and the heap usage, for the log.
void vcmiSwitchResourceSummary(char * out, size_t size);

// Takes the oldest unlogged record of the heap growing (see switch_heap.c) and writes it
// for the log. Returns 0 when there is none. Defined in the executable only.
int vcmiSwitchTakeHeapGrowth(char * out, size_t size);

#ifdef __cplusplus
}
#endif
