/*
 * CStopWatch.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#if defined(__FreeBSD__) || defined(__OpenBSD__)
	#include <sys/types.h>
	#include <sys/time.h>
	#include <sys/resource.h>
	#define TO_MS_DIVISOR (1000)
#else
	#include <ctime>
	// devkitA64 newlib on Switch: CLOCKS_PER_SEC is 100, and CLOCKS_PER_SEC / 1000 is a
	// division by zero that GCC compiles into a trap. Scale clock() up to milliseconds
	// there. Not an #if: glibc's CLOCKS_PER_SEC is a cast the preprocessor cannot evaluate.
	#define TO_MS_DIVISOR (CLOCKS_PER_SEC >= 1000 ? CLOCKS_PER_SEC / 1000 : 1)
	#define VCMI_CLOCK_SCALE (CLOCKS_PER_SEC >= 1000 ? 1 : 1000 / CLOCKS_PER_SEC)
#endif
#ifndef VCMI_CLOCK_SCALE
	#define VCMI_CLOCK_SCALE (1)
#endif

class CStopWatch
{
	si64 start;
	si64 last;
	si64 mem;

public:
	CStopWatch()
		: start(clock())
	{
		last=clock();
		mem=0;
	}

	si64 getDiff() //get diff in milliseconds
	{
		si64 ret = clock() - last;
		last = clock();
		return ret / TO_MS_DIVISOR;
	}
	void update()
	{
		last=clock();
	}
	void remember()
	{
		mem=clock();
	}
	si64 memDif()
	{
		return (clock()-mem) / TO_MS_DIVISOR;
	}

private:
	si64 clock() 
	{
	#if defined(__FreeBSD__) || defined(__OpenBSD__) // TODO: enable also for Apple?
		struct rusage usage;
		getrusage(RUSAGE_SELF, &usage);
		return static_cast<si64>(usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1000000 + usage.ru_utime.tv_usec + usage.ru_stime.tv_usec;
	#else
		return static_cast<si64>(std::clock()) * VCMI_CLOCK_SCALE;
	#endif
	}
};
