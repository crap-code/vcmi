// Nintendo Switch: keeps large aligned blocks for reuse instead of returning them to malloc.
//
// Mesa's nouveau driver uploads the screen texture through a staging buffer it gets
// from memalign(4096, ~2.5 MiB) every frame and frees a frame or two later; libnx
// allocates thread stacks with memalign too. newlib's memalign asks malloc for the
// size plus the alignment and gives the slack back, so a freed block is always a
// little smaller than the next request needs: the heap grew by 2.5 GiB in 12 minutes
// of play with 360 MiB in use, until a large request found no room.
//
// Blocks of 1 MiB or more from memalign are tracked here. A freed one is kept, and a
// request of the same size (up to a quarter smaller) at a matching alignment takes it
// back, so the same few blocks serve every frame. A request that finds no room gets
// the kept blocks returned to malloc first.
//
// Nobody may realloc such a block (realloc does not keep an alignment, so nobody does).
#include <reent.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "switch_diag.h"

void __malloc_lock(struct _reent * r);
void __malloc_unlock(struct _reent * r);
void * __real__memalign_r(struct _reent * r, size_t align, size_t size);
void __real__free_r(struct _reent * r, void * ptr);

#define LARGE_BLOCK ((size_t)1 << 20)
// Room for the stacks of every thread (each AI player starts its own workers) and the staging buffers
#define TRACKED_BLOCKS 128

typedef struct
{
	char * ptr;
	size_t size;
	int inUse;
	unsigned long lastUse;
} LargeBlock;

// Written under malloc's lock
static LargeBlock blocks[TRACKED_BLOCKS];
static unsigned long useCounter;
static unsigned long reusedCount;
static unsigned long allocatedCount;
static unsigned long untrackedCount;
// Range of the tracked blocks, read without the lock so that most frees skip it
static uintptr_t lowest = UINTPTR_MAX;
static uintptr_t highest = 0;

static LargeBlock * findKept(size_t align, size_t size)
{
	LargeBlock * best = NULL;
	for(int i = 0; i < TRACKED_BLOCKS; ++i)
	{
		LargeBlock * b = &blocks[i];
		if(b->ptr && !b->inUse && b->size >= size && b->size - size <= size / 4
			&& ((uintptr_t)b->ptr & (align - 1)) == 0 && (!best || b->size < best->size))
			best = b;
	}
	return best;
}

static void releaseKept(struct _reent * r)
{
	for(int i = 0; i < TRACKED_BLOCKS; ++i)
	{
		if(blocks[i].ptr && !blocks[i].inUse)
		{
			__real__free_r(r, blocks[i].ptr);
			blocks[i].ptr = NULL;
		}
	}
}

static void track(struct _reent * r, char * ptr, size_t size)
{
	// A free slot, or else the least recently used kept block's
	LargeBlock * slot = NULL;
	for(int i = 0; i < TRACKED_BLOCKS && !slot; ++i)
		if(!blocks[i].ptr)
			slot = &blocks[i];
	if(!slot)
	{
		for(int i = 0; i < TRACKED_BLOCKS; ++i)
			if(!blocks[i].inUse && (!slot || blocks[i].lastUse < slot->lastUse))
				slot = &blocks[i];
	}
	if(!slot)
	{
		++untrackedCount; // every slot holds a block in use
		return;
	}
	if(slot->ptr)
		__real__free_r(r, slot->ptr);

	slot->ptr = ptr;
	slot->size = size;
	slot->inUse = 1;
	slot->lastUse = ++useCounter;
	++allocatedCount;
	if((uintptr_t)ptr < __atomic_load_n(&lowest, __ATOMIC_RELAXED))
		__atomic_store_n(&lowest, (uintptr_t)ptr, __ATOMIC_RELAXED);
	if((uintptr_t)ptr + size > __atomic_load_n(&highest, __ATOMIC_RELAXED))
		__atomic_store_n(&highest, (uintptr_t)ptr + size, __ATOMIC_RELAXED);
}

void * __wrap__memalign_r(struct _reent * r, size_t align, size_t size)
{
	if(size < LARGE_BLOCK)
		return __real__memalign_r(r, align, size);

	__malloc_lock(r);
	LargeBlock * kept = findKept(align, size);
	if(kept)
	{
		kept->inUse = 1;
		kept->lastUse = ++useCounter;
		++reusedCount;
		__malloc_unlock(r);
		return kept->ptr;
	}

	char * ptr = __real__memalign_r(r, align, size);
	if(!ptr)
	{
		releaseKept(r);
		ptr = __real__memalign_r(r, align, size);
	}
	if(ptr)
		track(r, ptr, size);
	__malloc_unlock(r);
	return ptr;
}

void __wrap__free_r(struct _reent * r, void * ptr)
{
	const uintptr_t address = (uintptr_t)ptr;
	if(ptr && address >= __atomic_load_n(&lowest, __ATOMIC_RELAXED) && address < __atomic_load_n(&highest, __ATOMIC_RELAXED))
	{
		__malloc_lock(r);
		for(int i = 0; i < TRACKED_BLOCKS; ++i)
		{
			if(blocks[i].ptr == ptr && blocks[i].inUse)
			{
				blocks[i].inUse = 0;
				__malloc_unlock(r);
				return;
			}
		}
		__malloc_unlock(r);
	}
	__real__free_r(r, ptr);
}

void vcmiSwitchLargeBlockSummary(char * out, size_t size)
{
	unsigned long reused, allocated, untracked;
	int kept = 0;
	size_t keptBytes = 0;

	__malloc_lock(_REENT);
	reused = reusedCount;
	allocated = allocatedCount;
	untracked = untrackedCount;
	for(int i = 0; i < TRACKED_BLOCKS; ++i)
	{
		if(blocks[i].ptr && !blocks[i].inUse)
		{
			++kept;
			keptBytes += blocks[i].size;
		}
	}
	__malloc_unlock(_REENT);

	snprintf(out, size, "large blocks %lu reused, %lu allocated, %lu untracked, %d kept (%lu MiB)",
		reused, allocated, untracked, kept, (unsigned long)(keptBytes >> 20));
}
