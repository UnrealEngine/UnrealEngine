// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioMixerChannel.h"
#include "Containers/CircularQueue.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "LoudnessAccumulator.h"
#include "LoudnessBlockMeter.h"
#include "Delegates/Delegate.h"
#include "HAL/LowLevelMemTracker.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

// Test-signal injection (au.LoudnessMonitor.Inject.*) for validating the pipeline in playtests; never in Shipping.
#ifndef UE_AUDIO_LOUDNESS_INJECTION
#define UE_AUDIO_LOUDNESS_INJECTION (!UE_BUILD_SHIPPING)
#endif

class ISubmixBufferListener;
class USoundSubmix;

LLM_DECLARE_TAG_API(Audio_LoudnessMonitor, AUDIOMIXER_API);

namespace Audio
{
	class IAudioMixerPlatformInterface;

	using FLoudnessSegmentId = int32;

	/** Thresholds for the transient statistics of a loudness segment. Unset values use the au.LoudnessMonitor.* CVars. */
	struct FLoudnessSegmentSettings
	{
		/** Momentary loudness must exceed the preceding 2.6s of short-term loudness by this many LU to count as a jump. */
		TOptional<float> JumpThresholdLu;

		/** Momentary loudness must also reach this level to count as a jump. */
		TOptional<float> JumpFloorLufs;

		/** Minimum time between counted jumps. */
		TOptional<float> JumpDebounceSec;

		/** Short-term loudness above this level counts toward LoudSec. */
		TOptional<float> LoudCeilingLufs;

		/** Short-term loudness above this level counts toward VeryLoudSec. */
		TOptional<float> VeryLoudCeilingLufs;
	};

	/** Measurements accumulated by a loudness segment. Loudness and true peak are compensated for the segment's user gain; ClippedSec is not. */
	struct FLoudnessSummary
	{
		/** Bump when a statistic's definition or default threshold changes, so results stay comparable across versions. */
		static constexpr int32 HeuristicVersion = 2;

		static constexpr int32 NumShortTermHistogramBuckets = 14;
		static constexpr float ShortTermHistogramMinLufs = -50.f;
		static constexpr float ShortTermHistogramBucketWidthLu = 3.f;

		/** Seconds of rendered audio that were measured. */
		float MeasuredSec = 0.f;

		/** Seconds that were not measured: null output device, zero user gain or dropped blocks. */
		float ExcludedSec = 0.f;

		/** Seconds of measured audio whose momentary loudness was below the absolute gate. */
		float SilentSec = 0.f;

		/** Gated integrated loudness (ITU-R BS.1770-5). */
		TOptional<float> IntegratedLufs;

		/** Loudness range (EBU Tech 3342). */
		TOptional<float> LoudnessRangeLu;

		float MaxMomentaryLufs = BS1770::MinLufs;
		float MaxShortTermLufs = BS1770::MinLufs;

		int32 LoudnessJumpCount = 0;
		float MaxLoudnessJumpLu = 0.f;

		/** Highest peak in dBFS; dBTP when bPeakIsTruePeak. */
		float MaxPeakDb = BS1770::MinLufs;

		/** False if any measured block had au.LoudnessMonitor.TruePeak disabled, in which case MaxPeakDb may miss inter-sample peaks. */
		bool bPeakIsTruePeak = true;

		/** Seconds containing at least one sample beyond full scale before the output clamp. */
		float ClippedSec = 0.f;

		float LoudSec = 0.f;
		float VeryLoudSec = 0.f;

		/** Seconds of short-term loudness per 3 LU bucket starting at -50 LUFS. The first and last buckets are open-ended. */
		float ShortTermHistogramSec[NumShortTermHistogramBuckets] = {};

		/** Most recent user gain the measurements were compensated for. */
		float UserGainDb = 0.f;

		/** True if the user gain changed after measurement began. */
		bool bUserGainChanged = false;

		/** True if any measured audio included an au.LoudnessMonitor.Inject test signal. */
		bool bIsSynthetic = false;
	};

	/** Most recent uncompensated measurements of the output, for consumers that react to loudness as it happens. */
	struct FLoudnessLiveReading
	{
		float MomentaryLufs = BS1770::MinLufs;
		float ShortTermLufs = BS1770::MinLufs;
		float PeakDb = BS1770::MinLufs;
		bool bPeakIsTruePeak = false;
	};

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnLoudnessLiveReading, const FLoudnessLiveReading&);

	/** FLoudnessMonitor
	 *
	 * Measures the loudness of a mixer device's final output or one tapped submix. Created on first use while
	 * au.LoudnessMonitor.Enabled is set (FMixerDevice::GetOrCreateLoudnessMonitor), and measures only while at least one
	 * segment or live-reading listener is open. Callers own when segments begin and end; the monitor has no notion of
	 * sessions, matches or levels.
	 */
	class FLoudnessMonitor
	{
	public:
		AUDIOMIXER_API FLoudnessMonitor(TArrayView<const EAudioMixerChannel::Type> InChannelTypes, float InSampleRate);
		AUDIOMIXER_API ~FLoudnessMonitor();

		/** Game thread. Stops the ticker and detaches the submix tap, for an owner that must leak the monitor because the render thread may still use it. */
		AUDIOMIXER_API void DetachForLeak();

		/** Audio render thread. Called with the final output buffer of every render callback. Only modified by audible test-signal injection. Buffers whose channel count no longer matches the meter, such as after a device swap, are not measured. Time rendered to a null output device is excluded from measurement. */
		AUDIOMIXER_API void OnRenderExit(TArrayView<float> InOutputBuffer, int32 InNumChannels, bool bInOutputIsNullDevice);

		/** Any thread but the render thread, as during a device swap. The render thread adopts the new channel layout before its next buffer. */
		AUDIOMIXER_API void OnDeviceSwap(TArrayView<const EAudioMixerChannel::Type> InChannelTypes);

		/** Game thread. Listener to register on the submix to measure. Measuring it instead of the final output also needs SetMeasuredSubmixTap. */
		AUDIOMIXER_API TSharedRef<ISubmixBufferListener> GetSubmixTap();

		/** Game thread. Measures what the submix tap receives from InSubmix instead of the final output; null measures the final output.
		 *  Render time while the tap delivers no buffers counts as excluded. Changing the source with segments open merges both signals
		 *  into them, so select it before opening segments. */
		AUDIOMIXER_API void SetMeasuredSubmixTap(const USoundSubmix* InSubmix);
		AUDIOMIXER_API bool IsMeasuringSubmixTap() const;

		/** Unique per monitor, so a monitor replaced by a device re-init can be told apart even at the same address. */
		AUDIOMIXER_API uint32 GetInstanceId() const;

		/** Whether the au.LoudnessMonitor.Enabled killswitch currently allows measurement. */
		static AUDIOMIXER_API bool IsEnabled();

		/** Whether au.LoudnessMonitor.TruePeak currently selects true peak over sample peak. */
		static AUDIOMIXER_API bool IsTruePeakEnabled();

		/** Game thread. Open a segment that accumulates measurements until it is ended. Returns INDEX_NONE while au.LoudnessMonitor.Enabled is 0 or if too many segments are open. Ids are unique across monitors. */
		AUDIOMIXER_API FLoudnessSegmentId BeginSegment(const FLoudnessSegmentSettings& InSettings = {});

		/** Game thread. Summary of everything measured since the segment began. The segment stays open. Unset if the segment is unknown or measurement is disabled. */
		AUDIOMIXER_API TOptional<FLoudnessSummary> CheckpointSegment(FLoudnessSegmentId InSegmentId);

		/** Game thread. Final summary of the segment, which is then closed. Unset if the segment is unknown or measurement is disabled. */
		AUDIOMIXER_API TOptional<FLoudnessSummary> EndSegment(FLoudnessSegmentId InSegmentId);

		/** Game thread. Linear gain the user applied to the whole measured mix after any dynamics processing (for example a main volume
		 *  slider), compensated out of the segment's measurements. Zero excludes time from measurement; exclude rather than compensate a
		 *  gain applied before compressors or limiters, which can't be inverted. */
		AUDIOMIXER_API void SetSegmentUserGain(FLoudnessSegmentId InSegmentId, float InLinearGain);

		AUDIOMIXER_API int32 GetNumOpenSegments() const;

		/** Game thread. Listeners are notified of every 100ms block, in order, from the monitor's ticker (up to 0.25s later). Returns an invalid handle while au.LoudnessMonitor.Enabled is 0; listeners are removed when it is turned off or the monitor is replaced by a device re-init. */
		AUDIOMIXER_API FDelegateHandle AddLiveReadingListener(FOnLoudnessLiveReading::FDelegate&& InDelegate);
		AUDIOMIXER_API void RemoveLiveReadingListener(FDelegateHandle InHandle);

		/** Game thread. Unset until measurement has produced a momentary reading. */
		AUDIOMIXER_API TOptional<FLoudnessLiveReading> GetLiveReading() const;

		AUDIOMIXER_API void LogState() const;

	private:
		class FSegment;
		struct FPendingLayout;

		struct FRenderBlock
		{
			FLoudnessBlock Block;
			uint32 Generation = 0;
			bool bExcluded = false;
			bool bInjected = false;
			bool bDiscontinuity = false;
			int32 NumDroppedBefore = 0;
		};

		class FSubmixTap;

		void MeasureBuffer(TArrayView<const float> InBuffer, int32 InNumChannels, bool bInInjected, uint32 InSelection);
		void MeasureChunk(TArrayView<const float> InChunk, uint32 InGeneration, bool bInExcluded, bool bInInjected);

#if UE_AUDIO_LOUDNESS_INJECTION
		/** Adds the configured test signal to InOutChunk. Returns false if the signal is silent for this chunk. */
		bool AddInjectedSignal(TArrayView<float> InOutChunk);

		TArray<float> InjectScratch;
		double InjectPhase = 0.0;
		int64 InjectElapsedFrames = 0;
		uint32 InjectNoiseState = 0x9E3779B9u;
		int32 LastInjectMode = 0;
#endif // UE_AUDIO_LOUDNESS_INJECTION

		bool Tick(float InDeltaTime);
		void DrainRenderBlocks();
		void UpdateRenderActive();
		void ResetSlidingLoudness();
		void AdvanceSelection(bool bInSubmixTap);
		void AccountForDroppedBlocks(int32 InNumDroppedBlocks);
		void AdoptPendingLayout();
		void AddUnmeasuredFrames(int32 InNumFrames);

		// Set by every OnRenderExit, so the submix tap's buffers are excluded too while the device renders to a null output.
		std::atomic<bool> bOutputIsNullDevice { false };
		const uint32 InstanceId;
		const float SampleRate;

		// Render thread only, except BlockDurationSec: set once from the initial meter, so game-thread code never reads Meter.
		FLoudnessBlockMeter Meter;
		const float BlockDurationSec;
		int32 NumMismatchedFrames = 0;
		bool bTapBufferSinceRenderExit = false;
		uint32 MeterGeneration = 0;
		bool bBlockExcluded = false;
		bool bBlockInjected = false;
		bool bPendingDiscontinuity = false;

		// Single producer (render thread), single consumer (game thread).
		TCircularQueue<FRenderBlock> RenderBlocks;
		std::atomic<bool> bRenderActive { false };
		std::atomic<uint32> RenderSelection { 0 };
		std::atomic<int32> NumPendingDroppedBlocks { 0 };
		std::atomic<bool> bTapSilent { false };
		// From OnDeviceSwap to the render thread, and back for the game thread to free.
		std::atomic<FPendingLayout*> PendingLayout { nullptr };
		std::atomic<FPendingLayout*> RetiredLayout { nullptr };
		// Copy for diagnostics, since a device swap replaces Meter off the game thread.
		std::atomic<int32> MeterNumChannels;
		std::atomic<int32> NumMismatchedBuffers { 0 };
		std::atomic<bool> bTruePeakRequested { true };
		std::atomic<const USoundSubmix*> TappedSubmix { nullptr };
		TSharedPtr<FSubmixTap> SubmixTap;

		// Game thread only.
		FLoudnessSlidingWindow SlidingLoudness;
		TMap<FLoudnessSegmentId, TUniquePtr<FSegment>> Segments;
		uint32 DrainedGeneration = 0;
		bool bLoggedTapSilent = false;
		TOptional<FLoudnessLiveReading> LiveReading;
		TArray<FLoudnessLiveReading> PendingLiveReadings;
		// Shared so a broadcast can outlive the monitor if a listener tears the device down.
		struct FLiveListeners
		{
			FOnLoudnessLiveReading Delegate;
			uint32 SourceGeneration = 0;
			// Swapped with PendingLiveReadings for each broadcast, so neither reallocates.
			TArray<FLoudnessLiveReading> BroadcastReadings;
		};
		TSharedRef<FLiveListeners> LiveListeners = MakeShared<FLiveListeners>();
		FTSTicker::FDelegateHandle TickerHandle;
	};
}
