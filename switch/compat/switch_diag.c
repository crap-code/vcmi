// Nintendo Switch: resource figures for the log, to tell running out of threads from
// running out of memory (libnx reports both as ENOMEM when a thread cannot be created).
#include <switch.h>
#include <malloc.h>
#include <stdio.h>

#include "switch_diag.h"

extern char * fake_heap_start;
extern char * fake_heap_end;

void vcmiSwitchResourceSummary(char * out, size_t size)
{
	s64 threads = -1, threadLimit = -1;
	u64 limitInfo = 0;
	if(R_SUCCEEDED(svcGetInfo(&limitInfo, InfoType_ResourceLimit, INVALID_HANDLE, 0)) && limitInfo != INVALID_HANDLE)
	{
		Handle limit = (Handle)limitInfo;
		svcGetResourceLimitCurrentValue(&threads, limit, LimitableResource_Threads);
		svcGetResourceLimitLimitValue(&threadLimit, limit, LimitableResource_Threads);
		svcCloseHandle(limit);
	}

	struct mallinfo heap = mallinfo();
	unsigned long heapSize = (unsigned long)(fake_heap_end - fake_heap_start);
	snprintf(out, size, "threads %lld of %lld, heap in use %lu MiB, taken from system %lu of %lu MiB",
		(long long)threads, (long long)threadLimit,
		(unsigned long)heap.uordblks >> 20, (unsigned long)heap.arena >> 20, heapSize >> 20);
}
