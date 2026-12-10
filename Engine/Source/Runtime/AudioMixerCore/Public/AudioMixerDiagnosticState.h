// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include <atomic>

namespace Audio
{
	/** Per-interface audio render diagnostics (underrun bookkeeping). Held by IAudioMixerPlatformInterface via TPimplPtr and reached through GetDiagnosticState(); future home for the other diagnostic flags. */
	class FAudioMixerDiagnosticState
	{
	public:
		explicit FAudioMixerDiagnosticState(const int32 InInstanceID);

		/** Cumulative lifetime output-buffer underruns; monotonic (never reset), so callers wanting per-interval counts must diff consecutive reads. Exported: read cross-module by the AudioMixer watchdog. */
		AUDIOMIXERCORE_API int32 GetNumOutputBufferUnderruns() const;

#if !UE_BUILD_SHIPPING
		/** Test hook: raise the underrun counter to exercise starvation detection without a real starve. Exported: driven cross-module by the AudioMixer watchdog's ForceUnderruns path. */
		AUDIOMIXERCORE_API void DebugInjectOutputBufferUnderruns(const int32 InNumUnderruns);
#endif // !UE_BUILD_SHIPPING

		/** Called from ReadNextBuffer (platform callback thread, serialized under the device-swap lock): account one underrun and emit the throttled starvation warning (throttle window from au.MinLogTimeBetweenUnderrunWarnings). */
		void RecordOutputBufferUnderrun(const float InMinTimeBetweenWarningsMs);

		/** Called from ReadNextBuffer (platform callback thread): a clean buffer went through; log the recovery summary if we had warned, then clear the window. */
		void RecordOutputBufferSuccess();

	private:
		bool   bWarnedBufferUnderrun = false;
		/** Atomic: incremented on the render thread, read and test-injected from the game thread. */
		std::atomic<int32> UnderrunCount { 0 };
		int32  CurrentUnderrunCount = 0;
		uint64 TimeLastWarningCycles = 0;
		const int32 InstanceID = -1;
	};
}
