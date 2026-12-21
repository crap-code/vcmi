// Nintendo Switch: records what makes the heap grow, for the log.
//
// newlib's malloc never gives memory in the middle of the heap back to the
// system, so a short burst of allocations or fragmentation leaves the heap at its
// high-water mark. When it reaches the end of the heap, the next large request
// (such as a thread's stack) fails. Every time malloc takes another 64 MiB, or a
// request of 8 MiB or more, or fails to get memory, the call stack is recorded
// here; vcmiSwitchTakeHeapGrowth hands the records to the logger later, since
// nothing may allocate while malloc holds its lock.
#include <switch.h>
#include <reent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "switch_diag.h"

void __malloc_lock(struct _reent * r);
void __malloc_unlock(struct _reent * r);
void * __real__sbrk_r(struct _reent * r, ptrdiff_t incr);

#define GROWTH_EVENTS 48
#define GROWTH_FRAMES 16
#define GROWTH_STEP ((size_t)64 << 20)
#define LARGE_REQUEST ((ptrdiff_t)8 << 20)

typedef struct
{
	ptrdiff_t request;
	size_t total;
	int failed;
	uintptr_t frames[GROWTH_FRAMES];
} GrowthEvent;

// Written and read only under malloc's lock
static GrowthEvent events[GROWTH_EVENTS];
static unsigned eventsWritten;
static unsigned eventsRead;
static size_t taken;
static size_t lastRecorded;

static void record(ptrdiff_t request, int failed)
{
	GrowthEvent * event = &events[eventsWritten % GROWTH_EVENTS];
	event->request = request;
	event->total = taken;
	event->failed = failed;

	// Walk the AArch64 frame records: [fp] is the caller's fp, [fp + 8] the return address
	uintptr_t fp = (uintptr_t)__builtin_frame_address(0);
	int count = 0;
	while(count < GROWTH_FRAMES && fp != 0 && (fp & 0xF) == 0)
	{
		// A frame without a record could leave a wild pointer: read only mapped, readable memory
		MemoryInfo info;
		u32 pageInfo;
		if(R_FAILED(svcQueryMemory(&info, &pageInfo, fp)) || !(info.perm & Perm_R)
			|| fp + 2 * sizeof(uintptr_t) > info.addr + info.size)
			break;
		const uintptr_t * frameRecord = (const uintptr_t *)fp;
		uintptr_t next = frameRecord[0];
		uintptr_t returnAddress = frameRecord[1];
		if(returnAddress == 0)
			break;
		event->frames[count++] = returnAddress;
		if(next <= fp || next - fp > ((uintptr_t)1 << 20))
			break;
		fp = next;
	}
	for(; count < GROWTH_FRAMES; ++count)
		event->frames[count] = 0;

	++eventsWritten;
	if(eventsWritten - eventsRead > GROWTH_EVENTS)
		eventsRead = eventsWritten - GROWTH_EVENTS;
}

void * __wrap__sbrk_r(struct _reent * r, ptrdiff_t incr)
{
	void * result = __real__sbrk_r(r, incr);
	if(result == (void *)-1)
	{
		record(incr, 1);
		return result;
	}

	if(incr < 0)
	{
		taken -= (size_t)(-incr);
		if(taken < lastRecorded)
			lastRecorded = taken;
	}
	else if(incr > 0)
	{
		taken += (size_t)incr;
		if(incr >= LARGE_REQUEST || taken >= lastRecorded + GROWTH_STEP)
		{
			record(incr, 0);
			lastRecorded = taken;
		}
	}
	return result;
}

int vcmiSwitchTakeHeapGrowth(char * out, size_t size)
{
	GrowthEvent event;
	int have = 0;

	__malloc_lock(_REENT);
	if(eventsRead != eventsWritten)
	{
		event = events[eventsRead % GROWTH_EVENTS];
		++eventsRead;
		have = 1;
	}
	__malloc_unlock(_REENT);

	if(!have)
		return 0;

	// Addresses are relative to this function, whose own address in the ELF turns them into code locations
	int written = snprintf(out, size, "heap %s %ld KiB, %lu MiB taken; anchor %lx; stack",
		event.failed ? "FAILED to grow by" : "grew by", (long)(event.request >> 10),
		(unsigned long)(event.total >> 20), (unsigned long)(uintptr_t)vcmiSwitchTakeHeapGrowth);
	for(int i = 0; i < GROWTH_FRAMES && event.frames[i] != 0 && written > 0 && (size_t)written < size; ++i)
		written += snprintf(out + written, size - written, " %lx", (unsigned long)event.frames[i]);
	return 1;
}
