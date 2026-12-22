/*
 * FramerateManager.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "FramerateManager.h"

#include "../../lib/CConfigHandler.h"

#ifdef VCMI_SWITCH
#include <switch.h>
#endif

namespace
{
/// Two frames in a row that change more of the screen than this, e.g. by scrolling, keep the full frame rate.
/// A single one is usually a step of a map animation or a window that opened
constexpr int largeChangePercent = 10;
constexpr auto fullRateHold = std::chrono::milliseconds(500);
constexpr auto statisticsInterval = std::chrono::minutes(1);
}

FramerateManager::FramerateManager(int targetFrameRate)
	: targetFrameTime(Duration(std::chrono::seconds(1)) / targetFrameRate)
	, lastFrameIndex(0)
	, lastFrameTimes({})
	, lastTimePoint(Clock::now())
	, vsyncEnabled(settings["video"]["vsync"].Bool())
	, adaptive(settings["video"]["adaptiveFramerate"].Bool())
	, fullRateUntil(Clock::now())
	, statisticsStart(Clock::now())
{
	std::ranges::fill(lastFrameTimes, targetFrameTime);
#ifdef VCMI_SWITCH
	psmInitialize();
#endif
}

void FramerateManager::reportScreenChange(int changedRows, int totalRows)
{
	statistics.changedRows += changedRows;
	statistics.totalRows += totalRows;
	const bool largeChange = changedRows * 100 > totalRows * largeChangePercent;
	if(largeChange && previousLargeChange)
		fullRateUntil = Clock::now() + fullRateHold;
	previousLargeChange = largeChange;
}

void FramerateManager::reportCursorMove()
{
	fullRateUntil = Clock::now() + fullRateHold;
}

void FramerateManager::reportPresent(bool presented)
{
	framePresented = presented;
}

void FramerateManager::framerateDelay()
{
	const TimePoint frameEnd = Clock::now();
	Duration timeSpentBusy = frameEnd - lastTimePoint;
	const bool reduced = adaptive && frameEnd >= fullRateUntil;

	// Not left to vsync: with several buffers in the swap chain a present may not wait at all, and the
	// Switch ran at about 80 frames a second. After a present that waited, no time is left to sleep
	Duration frameTime = targetFrameTime;
	if(reduced)
		frameTime = targetFrameTime * 2;
	if(timeSpentBusy < frameTime)
		std::this_thread::sleep_for(frameTime - timeSpentBusy);

	++statistics.frames;
	statistics.presented += framePresented;
	statistics.reduced += reduced;
	framePresented = true;
	if(frameEnd - statisticsStart >= statisticsInterval)
		logStatistics(frameEnd);

	// compute actual timeElapsed taking into account actual sleep interval
	// limit it to 100 ms to avoid breaking animation in case of huge lag (e.g. triggered breakpoint)
	TimePoint currentTicks = Clock::now();
	Duration timeElapsed = currentTicks - lastTimePoint;
	if(timeElapsed > std::chrono::milliseconds(100))
		timeElapsed = std::chrono::milliseconds(100);

	lastTimePoint = currentTicks;
	lastFrameIndex = (lastFrameIndex + 1) % lastFrameTimes.size();
	lastFrameTimes[lastFrameIndex] = timeElapsed;
	elapsedSinceConsumed += timeElapsed;
}

void FramerateManager::logStatistics(TimePoint now)
{
	const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now - statisticsStart).count();
	const auto percentOfFrames = [this](int count) { return statistics.frames ? count * 100 / statistics.frames : 0; };
	std::string battery;
#ifdef VCMI_SWITCH
	u32 charge = 0;
	PsmChargerType charger = PsmChargerType_Unconnected;
	if(R_SUCCEEDED(psmGetBatteryChargePercentage(&charge)) && R_SUCCEEDED(psmGetChargerType(&charger)))
		battery = boost::str(boost::format(", battery %d%%%s") % charge % (charger == PsmChargerType_Unconnected ? "" : " charging"));
#endif
	logGlobal->info("Frames: %d in %d s, %d%% presented, %d%% at reduced rate, %d%% of rows uploaded%s",
		statistics.frames, seconds, percentOfFrames(statistics.presented), percentOfFrames(statistics.reduced),
		statistics.totalRows ? static_cast<int>(statistics.changedRows * 100 / statistics.totalRows) : 0, battery);

	statistics = Statistics();
	statisticsStart = now;
}

void FramerateManager::skipFrame()
{
	lastTimePoint = Clock::now();
}

ui32 FramerateManager::getElapsedMilliseconds() const
{
	return lastFrameTimes[lastFrameIndex] / std::chrono::milliseconds(1);
}

ui32 FramerateManager::consumeElapsedMilliseconds()
{
	ui32 result = elapsedSinceConsumed / std::chrono::milliseconds(1);
	elapsedSinceConsumed -= std::chrono::milliseconds(result);
	return result;
}

ui32 FramerateManager::getFramerate() const
{
	Duration accumulatedTime = std::accumulate(lastFrameTimes.begin(), lastFrameTimes.end(), Duration());

	auto actualFrameTime = accumulatedTime / lastFrameTimes.size();
	if(actualFrameTime == actualFrameTime.zero())
		return 0;

	return std::round(std::chrono::duration<double>(1) / actualFrameTime);
};
