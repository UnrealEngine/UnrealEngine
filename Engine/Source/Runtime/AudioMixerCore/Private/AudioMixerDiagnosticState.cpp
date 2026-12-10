// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioMixerDiagnosticState.h"

#include "AudioMixerLog.h"
#include "HAL/PlatformTime.h"

namespace Audio
{
	FAudioMixerDiagnosticState::FAudioMixerDiagnosticState(const int32 InInstanceID)
		: InstanceID(InInstanceID)
	{
	}

	int32 FAudioMixerDiagnosticState::GetNumOutputBufferUnderruns() const
	{
		return UnderrunCount.load(std::memory_order_relaxed);
	}

#if !UE_BUILD_SHIPPING
	void FAudioMixerDiagnosticState::DebugInjectOutputBufferUnderruns(const int32 InNumUnderruns)
	{
		if (InNumUnderruns <= 0)
		{
			return;
		}
		// Clamp to the headroom below MAX_int32: the watchdog diffs this cumulative counter per tick, so a wrap to negative would read as a huge negative delta. Debug-only, so the load/add race against the render thread is a benign backstop.
		const int32 Headroom = MAX_int32 - UnderrunCount.load(std::memory_order_relaxed);
		UnderrunCount.fetch_add(InNumUnderruns < Headroom ? InNumUnderruns : Headroom, std::memory_order_relaxed);
	}
#endif // !UE_BUILD_SHIPPING

	void FAudioMixerDiagnosticState::RecordOutputBufferUnderrun(const float InMinTimeBetweenWarningsMs)
	{
		UnderrunCount.fetch_add(1, std::memory_order_relaxed);
		CurrentUnderrunCount++;

		if (!bWarnedBufferUnderrun)
		{
			const float ElapsedTimeInMs = static_cast<float>(FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - TimeLastWarningCycles));
			if (ElapsedTimeInMs > InMinTimeBetweenWarningsMs)
			{
				// Things to try: increase # output buffers, give the audio-render thread time to run (affinity/priority), reduce # sounds playing.
				UE_LOGF(LogAudioMixer, Display, "Audio Buffer Underrun (starvation) detected. InstanceID=%d", InstanceID);
				bWarnedBufferUnderrun = true;
				TimeLastWarningCycles = FPlatformTime::Cycles64();
			}
		}
	}

	void FAudioMixerDiagnosticState::RecordOutputBufferSuccess()
	{
		if (bWarnedBufferUnderrun)
		{
			UE_LOGF(LogAudioMixerDebug, Log, "Audio had %d underruns [Total: %d], InstanceID=%d", CurrentUnderrunCount, UnderrunCount.load(std::memory_order_relaxed), InstanceID);
		}

		CurrentUnderrunCount = 0;
		bWarnedBufferUnderrun = false;
	}
}
