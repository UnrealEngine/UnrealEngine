// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameRate.h"
#include "Misc/Optional.h"
#include "Misc/QualifiedFrameTime.h"
#include "Misc/Timecode.h"
#include "Templates/SharedPointer.h"

namespace UE
{
	class FInheritedContextScope;
	class FInheritedContextBase;
}

/**
 * Provides global game timing information (delta time, current time etc).
 * The current time is set each frame by the game thread. It may then be retrieved by the game thread and other task threads via FAppTime::Get().
 * The value from the game thread is pipelined through the TaskGraph such that child tasks receive the correct value for the frame the tasks were spawned in.
 */
class FAppTime
{
	friend UE::FInheritedContextScope;
	friend UE::FInheritedContextBase;

public:
#if WITH_FIXED_TIME_STEP_SUPPORT
	/** Holds a flag whether we want to use a fixed time step or not. */
	bool bUseFixedTimeStep = false;
#else
	static constexpr bool bUseFixedTimeStep = false;
#endif

	/** Holds time step if a fixed delta time is wanted. */
	double FixedDeltaTime = 1 / 30.0;

	/** Holds current time. */
	double CurrentTime = 0.0;

	/** Holds previous value of CurrentTime. */
	double LastTime = 0.0;

	/** Holds current delta time in seconds. */
	double DeltaTime = 1 / 30.0;

	/** Holds time we spent sleeping in UpdateTimeAndHandleMaxTickRate() if our frame time was smaller than one allowed by target FPS. */
	double IdleTime = 0.0;

	/** Holds the amount of IdleTime that was LONGER than we tried to sleep. The OS can't sleep the exact amount of time, so this measures that overshoot. */
	double IdleTimeOvershoot = 0.0;

	/** Holds overall game time. */
	double GameTime = 0.0;

	/** Holds the current frame time and framerate. */
	TOptional<FQualifiedFrameTime> CurrentFrameTime;

	FTimecode GetTimecode() const
	{
		if (CurrentFrameTime.IsSet())
		{
			return CurrentFrameTime->ToTimecode();
		}

		return FTimecode();
	}

	FFrameRate GetTimecodeFrameRate() const
	{
		if (CurrentFrameTime.IsSet())
		{
			return CurrentFrameTime->Rate;
		}

		return FFrameRate();
	}

	//
	// Returns the FAppTime value for the current thread's time context. May be called by the game thread, or decendent TaskGraph tasks of the game thread.
	// Calling this function from any other context will result in an ensure failure. This is because the game thread is the authority on the FAppTime value,
	// and this value is pipelined through the TaskGraph so that decendent tasks receive the correct time value for the frame they belong to.
	// Reading the FAppTime value outside of these contexts is a data race with the game thread.
	//
	static CORE_API const FAppTime& Get();

	//
	// Sets the new FAppTime value.
	// May only be called from the game thread
	//
	static CORE_API void Set(const FAppTime& NewValue);

	UE_DEPRECATED(5.8,
		"Do not call FAppTime::Get_UnsafeNoCheck() in new engine code. This function is provided "
		"as a temporary measure to avoid triggering the time context ensure in FAppTime::Get() "
		"for engine systems that read the FAppTime value in a non-threadsafe manner, until those "
		"systems can be refactored.")
	static CORE_API const FAppTime& Get_UnsafeNoCheck();

private:
	static FAppTime GameThreadInstance;
	static thread_local TSharedPtr<const FAppTime> TLSInstance;

	[[nodiscard]] static CORE_API TSharedPtr<const FAppTime> Fork();
	static CORE_API void Restore(TSharedPtr<const FAppTime>&& Ptr);
};
