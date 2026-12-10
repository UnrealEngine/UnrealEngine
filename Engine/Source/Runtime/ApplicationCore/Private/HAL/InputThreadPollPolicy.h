// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::InputThread::Private
{
	/**
	 * Decides from the game thread's frame times whether it ticks fast enough that the input thread's own polls are
	 * redundant: the game thread polls the devices right before every frame's drain, so at or above input.Thread.Hz a
	 * thread poll never lands between two of them. Judged on the median frame time of each window of WindowFrames frames,
	 * so a hitch does not flip it, and it resumes only below ResumeFraction of the threshold so a frame rate hovering
	 * at the threshold does not flap.
	 */
	class FFrameRatePollPausePolicy
	{
	public:
		static constexpr int32 WindowFrames = 32;
		static constexpr double ResumeFraction = 0.9;

		/** Feeds one game thread frame time. With ThresholdHz <= 0 it still measures the median but never wants the pause. */
		void AddFrame(double FrameSeconds, double ThresholdHz);

		bool WantsPause() const
		{
			return bWantsPause;
		}

		/** Median frame time of the last full window; 0 before the first window fills. */
		double GetMedianFrameSeconds() const
		{
			return MedianFrameSeconds;
		}

		void Reset();

	private:
		double WindowFrameSeconds[WindowFrames] = {};
		int32 NumWindowFrames = 0;
		double MedianFrameSeconds = 0.0;
		bool bWantsPause = false;
	};

	/**
	 * How long the game thread may go without polling before the hitch watchdog polls in its place: twice its recent
	 * frame time, but at least two input thread ticks and at most MaxGameThreadStallSeconds.
	 */
	double GetGameThreadStallSeconds(double GameThreadFrameSeconds, double InputTickSeconds);

	inline constexpr double MaxGameThreadStallSeconds = 0.05;

	/** Called by FGenericPlatformInputPump for every game thread poll while the input thread runs. Game thread only. */
	void OnGameThreadPoll();
}
