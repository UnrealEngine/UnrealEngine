// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "HAL/ThreadSafeCounter.h"
#include "Templates/Atomic.h"
#include "Templates/SharedPointer.h"
#include <atomic>

class FRunnable;
class FMoviePlayerWidgetRenderer;
class IMovieStreamer;

/** True when MoviePlayer.FrameExactLoadingThread is on: the loading thread ticks the movie streamer right before each draw, and its shutdown does not wait out a sleep. */
bool IsFrameExactLoadingThread();

/**
 * This class will handle all the nasty bits about running Slate on a separate thread
 * and then trying to sync it up with the game thread and the render thread simultaneously
 */
class FSlateLoadingSynchronizationMechanism
{
public:
	FSlateLoadingSynchronizationMechanism(
		TSharedPtr<FMoviePlayerWidgetRenderer, ESPMode::ThreadSafe> InWidgetRenderer,
		const TSharedPtr<IMovieStreamer, ESPMode::ThreadSafe>& InMovieStreamer, bool bInRequireMovieFrame = false);
	~FSlateLoadingSynchronizationMechanism();
	
	/** Sets up the locks in their proper initial state for running */
	void Initialize();

	/** Cleans up the slate thread */
	void DestroySlateThread();

	// TEMPTEST: asks the loading thread to finish its current pass and exit without waiting for it.
	void RequestSlateThreadStop();

	/** Handles the strict alternation of the slate drawing passes */
	bool IsSlateDrawPassEnqueued();
	void SetSlateDrawPassEnqueued();
	void ResetSlateDrawPassEnqueued();

	/** Handles the counter to determine if the slate thread should keep running */
	bool IsSlateMainLoopRunning();
	void SetSlateMainLoopRunning();
	void ResetSlateMainLoopRunning();

	/** The main loop to be run from the Slate thread */
	void SlateThreadRunMainLoop();
	/** The main loop could not be initialized */
	void SlateThreadInitFailed();

	/** Never blocks, so a caller suspending rendering can keep pumping messages between tries. */
	bool IsLoadingThreadIdle();

private:

	/** Used as a spin lock when we're running the primary loading loop, so that we can shutdown safely. */
	TAtomic<bool> bMainLoopRunning;

	/**
	 * This counter handles running the main loop of the slate thread
	 */
	FThreadSafeCounter IsRunningSlateMainLoop;
	/**
	 * This counter handles strict alternation between the slate thread and the render thread
	 * for passing Slate render draw passes between each other.
	 */
	FThreadSafeCounter IsSlateDrawEnqueued;

	/**
	* This counter is used to generate a unique id for each new instance of the loading thread
	*/
	static FThreadSafeCounter LoadingThreadInstanceCounter;

	/** The worker thread that will become the Slate thread */
	FRunnableThread* SlateLoadingThread;
	FRunnable* SlateRunnableTask;

	TSharedPtr<FMoviePlayerWidgetRenderer, ESPMode::ThreadSafe> WidgetRenderer;
	/** Holds the current MovieStreamer. */
	TSharedPtr<IMovieStreamer, ESPMode::ThreadSafe> MovieStreamer;
	/** Skip empty video updates to avoid a black flash, without pausing playback. */
	const bool bRequireMovieFrame;

	/** Wakes the loading loop out of its frame wait so shutting it down does not wait out a sleep (MoviePlayer.FrameExactLoadingThread). */
	class FEvent* SlateLoopWakeEvent = nullptr;

	/** Triggered when the render thread takes a draw pass, so the loop's shutdown wait ends right away (MoviePlayer.FrameExactLoadingThread). */
	class FEvent* DrawPassTakenEvent = nullptr;

	/** Held across each draw. Taken inside the renderer resource lock, so a game thread holding that lock never inverts with it. */
	FCriticalSection RenderCycleCS;

	/** The streamer ticks use the RHI but run outside RenderCycleCS, since taking it there could invert with the renderer resource lock. */
	std::atomic<bool> bStreamerTickInFlight{ false };
};
