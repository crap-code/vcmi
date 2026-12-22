/*
 * FramerateManager.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

/// Framerate manager controls current game frame rate by constantly trying to reach targeted frame rate
class FramerateManager
{
	using Clock = std::chrono::steady_clock;
	using TimePoint = Clock::time_point;
	using Duration = Clock::duration;

	/// cyclic buffer of durations of last frames
	std::array<Duration, 60> lastFrameTimes;

	Duration targetFrameTime;
	TimePoint lastTimePoint;

	/// index of last measured from in lastFrameTimes array
	ui32 lastFrameIndex;

	/// time not yet handed out by consumeElapsedMilliseconds
	Duration elapsedSinceConsumed = Duration::zero();

	bool vsyncEnabled;

	/// Frames that change little of the screen are rendered at half of the target frame rate
	bool adaptive;
	/// Full frame rate is kept until this time, after a frame that changed much of the screen
	TimePoint fullRateUntil;
	bool previousLargeChange = false;
	bool framePresented = true;

	struct Statistics
	{
		int frames = 0;
		int presented = 0;
		int reduced = 0;
		int64_t changedRows = 0;
		int64_t totalRows = 0;
	};
	Statistics statistics;
	TimePoint statisticsStart;

	void logStatistics(TimePoint now);

public:
	FramerateManager(int targetFramerate);

	/// must be called every frame
	/// updates framerate calculations and executes sleep to maintain target frame rate
	void framerateDelay();

	/// Marks a frame that was not rendered, so its time is not passed to animations
	void skipFrame();

	/// Rows of the screen that changed in this frame. A large change keeps the full frame rate for a while
	void reportScreenChange(int changedRows, int totalRows);

	/// Whether this frame was presented. Vsync paces only a frame that was presented
	void reportPresent(bool presented);
	/// The cursor moved: it is drawn at the full frame rate, as it moves in steps at the reduced one
	void reportCursorMove();

	/// returns duration of last frame in seconds
	ui32 getElapsedMilliseconds() const;

	/// whole milliseconds elapsed since the last call, carrying the remainder over
	ui32 consumeElapsedMilliseconds();

	/// returns current estimation of frame rate
	ui32 getFramerate() const;
};
