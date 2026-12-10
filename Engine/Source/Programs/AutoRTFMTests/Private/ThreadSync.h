// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

// Thread synchronisation for tests with multiple steps.
namespace AutoRTFMTestUtils
{

// Limit waits to 30 seconds to allow for slow build machines.
inline constexpr std::chrono::seconds SyncTimeout{30};

// Increasing counter for arrival barriers (Arrive) or ordered steps (Reach).
// Waits use a condition variable. Check timeout results after joining; Catch2 is not thread-safe.
struct AUTORTFM_OPEN FThreadCounter
{
	// Registers one arrival.
	void Arrive()
	{
		{
			std::unique_lock Lock(Mutex);
			++Value;
		}
		CV.notify_all();
	}

	// Sets the counter to Stage. Callers must only advance it.
	void Reach(int Stage)
	{
		{
			std::unique_lock Lock(Mutex);
			Value = Stage;
		}
		CV.notify_all();
	}

	// Waits until the counter reaches Target. Returns false after SyncTimeout.
	[[nodiscard]] bool WaitAtLeast(int Target)
	{
		std::unique_lock Lock(Mutex);
		return CV.wait_for(Lock, SyncTimeout, [this, Target] { return Value >= Target; });
	}

private:
	int Value = 0;
	std::mutex Mutex;
	std::condition_variable CV;
};

// Coordinates two threads taking turns by signalling a state.
// Check HasTimedOut() after joining. Catch2 assertions are unsafe on workers and can roll back in closed code.
template <typename StateType>
struct AUTORTFM_OPEN TThreadEvent
{
	explicit TThreadEvent(StateType InitialState)
		: CurrentState(InitialState)
	{
	}

	void Signal(StateType State)
	{
		{
			std::unique_lock Lock(Mutex);
			CurrentState = State;
		}
		CV.notify_all();
	}

	void Wait(StateType State)
	{
		std::unique_lock Lock(Mutex);
		if (!CV.wait_for(Lock, SyncTimeout, [this, State] { return CurrentState == State; }))
		{
			bTimedOut = true;
		}
	}

	// Returns whether a wait timed out. Read after joining all threads.
	[[nodiscard]] bool HasTimedOut() const
	{
		std::unique_lock Lock(Mutex);
		return bTimedOut;
	}

private:
	StateType CurrentState;
	bool bTimedOut = false;
	mutable std::mutex Mutex;
	std::condition_variable CV;
};

} // namespace AutoRTFMTestUtils
