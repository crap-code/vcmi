/*
 * AsyncRunner.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include <tbb/task_arena.h>
#include <tbb/task_group.h>
#include <tbb/global_control.h>

// The Switch runs AI tasks on real threads (see run()); desktop test builds of the
// Switch port (VCMI_SWITCH_SHIM) take the same path.
#if defined(VCMI_SWITCH) || defined(VCMI_SWITCH_SHIM)
#define VCMI_ASYNC_REAL_THREADS
#endif

#ifdef VCMI_SWITCH
#include "switch/compat/switch_diag.h"
#include <tbb/enumerable_thread_specific.h>
#endif

#ifdef VCMI_ASYNC_REAL_THREADS
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>
#endif

/// Helper class for running asynchronous tasks using TBB thread pool
class AsyncRunner : boost::noncopyable
{
	tbb::task_arena arena;
	tbb::task_group taskGroup;
	tbb::global_control control;

#ifdef VCMI_ASYNC_REAL_THREADS
	// The Switch TBB shim is sequential; an AI turn blocks on the network thread, so running
	// it inline would deadlock. AI runners have their own worker threads instead, as oneTBB's
	// arena does: a worker runs queued tasks and then waits for the next one, and a new worker
	// starts only when every worker is busy, since an AI runs a few tasks at once and one may
	// wait for another. Workers live as long as the runner, so their stacks are allocated once,
	// early, and their per-thread state (such as Lua states) is kept, instead of a thread with
	// a new stack for every task in a heap that newlib's malloc lets fragment.
	bool useRealThreads;
	std::mutex poolMutex;
	std::condition_variable taskQueued;
	std::condition_variable allTasksDone;
	std::deque<std::function<void()>> queuedTasks;
	std::vector<std::thread> workers;
	size_t idleWorkers = 0;
	size_t unfinishedTasks = 0; // queued or running
	bool stopping = false;

	static void runTask(const std::function<void()> & task)
	{
		// As elsewhere, an uncaught exception ends the app: swallowing it would leave the game
		// waiting forever for a turn that never ends. Switch builds have no terminate handler
		// that logs the exception (CConsoleHandler is compiled out), so log it here.
		try
		{
			task();
		}
		catch(const std::exception & e)
		{
			logGlobal->error("Uncaught exception in async task: %s", e.what());
			std::terminate();
		}
		catch(...)
		{
			logGlobal->error("Uncaught unknown exception in async task");
			std::terminate();
		}
	}

	void workerLoop()
	{
		std::unique_lock<std::mutex> lock(poolMutex);
		for(;;)
		{
			taskQueued.wait(lock, [this]() { return stopping || !queuedTasks.empty(); });
			if(queuedTasks.empty())
				return; // stopping, and nothing left to run

			std::function<void()> task = std::move(queuedTasks.front());
			queuedTasks.pop_front();
			--idleWorkers;
			lock.unlock();

			runTask(task);
			task = nullptr; // the task's captures go before the lock is taken again

			lock.lock();
			++idleWorkers;
			--unfinishedTasks;
			allTasksDone.notify_all();
		}
	}

	bool onWorkerThread() const
	{
		for(const auto & worker : workers)
			if(worker.get_id() == std::this_thread::get_id())
				return true;
		return false;
	}

	void stopWorkers()
	{
		{
			std::lock_guard<std::mutex> lock(poolMutex);
			stopping = true;
		}
		taskQueued.notify_all();
		for(auto & worker : workers)
		{
			if(!worker.joinable())
				continue;
			if(worker.get_id() == std::this_thread::get_id())
			{
				// Destroyed by its own task: the thread cannot join itself, and libnx cannot detach
				logGlobal->error("An AI runner is destroyed on its own worker thread; that thread is left unjoined");
				continue;
			}
			worker.join();
		}
		workers.clear();
	}
#endif

	static int selectArenaSize()
	{
		// WARNING:
		// Due to blocking waits in AI logic, we require some oversubscription on system with small number of cores
		// othervice, it is possible for AI threads to stuck in blocking wait, while task that will unblock AI never assigned to worker thread
		// TBB provides resumable tasks support, however this support is not available on all systems (most notably - Android)
		// To work around this problem, request TBB to create few extra threads when running on CPU with low max concurrency
		// Issue confirmed to happen (but likely not limited to) on iPhone 12 Pro (2+4 cores) and on virtual systems with 2 cores
		int cores = tbb::this_task_arena::max_concurrency();
		int requiredWorkersCount = 4;
		return std::max(cores, requiredWorkersCount);
	}

public:
	explicit AsyncRunner(bool useRealThreads = false)
		:arena(selectArenaSize())
		,control(tbb::global_control::max_allowed_parallelism, selectArenaSize())
#ifdef VCMI_ASYNC_REAL_THREADS
		,useRealThreads(useRealThreads)
#endif
	{
#ifndef VCMI_ASYNC_REAL_THREADS
		(void)useRealThreads;
#endif
	}

	/// Runs the provided functor asynchronously on a thread from the TBB worker pool. Uncaught exception terminates the app.
	template<typename Functor>
	void run(Functor && f)
	{
#ifdef VCMI_ASYNC_REAL_THREADS
		if(useRealThreads)
		{
			std::function<void()> work(std::forward<Functor>(f));
			std::lock_guard<std::mutex> lock(poolMutex);
			queuedTasks.push_back(std::move(work));
			++unfinishedTasks;
			// At most as many workers as oneTBB's arena would have (see selectArenaSize, at least 4 so
			// that blocked AI tasks cannot starve the one that unblocks them); more tasks wait in turn
			const bool startWorker = queuedTasks.size() > idleWorkers && workers.size() < static_cast<size_t>(selectArenaSize());
#ifdef VCMI_SWITCH
			// Thread creation fails with ENOMEM whether threads or memory ran out: log both
			char resources[160];
			vcmiSwitchResourceSummary(resources, sizeof(resources));
			logGlobal->info("Queueing an AI task, %d workers (%d idle)%s; %s; per-thread values %d",
				static_cast<int>(workers.size()), static_cast<int>(idleWorkers), startWorker ? ", starting another" : "",
				resources, static_cast<int>(tbb::detail::ets_live_values().load()));
			char largeBlocks[160];
			vcmiSwitchLargeBlockSummary(largeBlocks, sizeof(largeBlocks));
			logGlobal->info("%s", largeBlocks);
			char growth[400];
			while(vcmiSwitchTakeHeapGrowth(growth, sizeof(growth)))
				logGlobal->info("%s", growth);
#endif
			if(!startWorker)
			{
				taskQueued.notify_one();
				return;
			}
			try
			{
				workers.emplace_back([this]() { workerLoop(); });
				++idleWorkers;
			}
			catch(const std::system_error & e)
			{
#ifdef VCMI_SWITCH
				vcmiSwitchResourceSummary(resources, sizeof(resources));
				logGlobal->error("Cannot start an AI worker thread (%s); %s", e.what(), resources);
#endif
				if(!workers.empty())
				{
					// The task waits for a busy worker instead of ending the game
					taskQueued.notify_one();
					return;
				}
				queuedTasks.pop_back();
				--unfinishedTasks;
				throw;
			}
			return;
		}
#endif
		// task_group would store the exception until wait() and silently cancel all tasks queued after it
		arena.enqueue(taskGroup.defer([f = std::forward<Functor>(f)]() noexcept { f(); }));
	}

	/// Waits for all previously enqueued task.
	/// Re-entrable - waiting for tasks does not prevent submitting new tasks
	void wait()
	{
#ifdef VCMI_ASYNC_REAL_THREADS
		if(useRealThreads)
		{
			// Waits for tasks queued meanwhile too, as task_group::wait does. A task waiting for
			// its own runner would wait for itself: it waits for the other tasks only.
			std::unique_lock<std::mutex> lock(poolMutex);
			const size_t ownTask = onWorkerThread() ? 1 : 0;
			allTasksDone.wait(lock, [this, ownTask]() { return unfinishedTasks <= ownTask; });
			return;
		}
#endif
		taskGroup.wait();
	}

	~AsyncRunner()
	{
		wait();
#ifdef VCMI_ASYNC_REAL_THREADS
		if(useRealThreads)
			stopWorkers();
#endif
	}
};
