// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessMonitor.h"

#include "AudioDeviceManager.h"
#include "AudioMixer.h"
#include "AudioMixerDevice.h"
#include "DSP/Dsp.h"
#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "ISubmixBufferListener.h"
#include "Logging/LogMacros.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Stats/Stats.h"

DEFINE_LOG_CATEGORY_STATIC(LogAudioLoudnessMonitor, Log, All);

CSV_DECLARE_CATEGORY_MODULE_EXTERN(AUDIOMIXERCORE_API, Audio);

LLM_DEFINE_TAG(Audio_LoudnessMonitor, NAME_None, TEXT("Audio"));

DECLARE_CYCLE_STAT(TEXT("Loudness Monitor"), STAT_AudioMixerLoudnessMonitor, STATGROUP_AudioMixer);
DECLARE_CYCLE_STAT(TEXT("Loudness Monitor Drain"), STAT_AudioMixerLoudnessMonitorDrain, STATGROUP_AudioMixer);

namespace Audio
{
	namespace LoudnessMonitorPrivate
	{
		// Ships off (0). Off from startup, no monitor is ever created. Turned off after use, the existing monitor stays but is inert:
		// it measures nothing and drops open segments and listeners.
		static int32 GLoudnessMonitorEnabled = 0;
		FAutoConsoleVariableRef CVarLoudnessMonitorEnabled(
			TEXT("au.LoudnessMonitor.Enabled"),
			GLoudnessMonitorEnabled,
			TEXT("If non-zero, the output loudness monitor measures while a segment or live-reading listener is open. Defaults to 0 (off)."),
			ECVF_Default);

		// Per-platform cost control (set in device profiles): true peak is about half the meter's cost.
		static int32 GTruePeakEnabled = 1;
		FAutoConsoleVariableRef CVarTruePeakEnabled(
			TEXT("au.LoudnessMonitor.TruePeak"),
			GTruePeakEnabled,
			TEXT("If non-zero, peaks are measured as 4x oversampled true peak. If zero, the cheaper sample peak is used, which can miss inter-sample peaks."),
			ECVF_Default);

#if UE_AUDIO_LOUDNESS_INJECTION
		static int32 GInjectMode = 0;
		FAutoConsoleVariableRef CVarInjectMode(
			TEXT("au.LoudnessMonitor.Inject.Mode"),
			GInjectMode,
			TEXT("Injects a test signal to validate loudness reporting. Reports are tagged IsSynthetic.\n")
			TEXT("0: Off, 1: Sine, 2: White noise, 3: Sine bursts (BurstOnSec every BurstPeriodSec, exercises loudness jumps)"),
			ECVF_Cheat);

		static float GInjectLevelDbfs = -14.f;
		FAutoConsoleVariableRef CVarInjectLevelDbfs(
			TEXT("au.LoudnessMonitor.Inject.LevelDbfs"),
			GInjectLevelDbfs,
			TEXT("Level of the injected signal on the front left and right channels. A 1kHz sine at X dBFS reads about X LUFS; noise reads higher because K-weighting boosts high frequencies."),
			ECVF_Cheat);

		static float GInjectFrequencyHz = 1000.f;
		FAutoConsoleVariableRef CVarInjectFrequencyHz(
			TEXT("au.LoudnessMonitor.Inject.FrequencyHz"),
			GInjectFrequencyHz,
			TEXT("Frequency of the injected sine."),
			ECVF_Cheat);

		static int32 GInjectAudible = 0;
		FAutoConsoleVariableRef CVarInjectAudible(
			TEXT("au.LoudnessMonitor.Inject.Audible"),
			GInjectAudible,
			TEXT("0: The test signal is only added to what the meter measures (players hear nothing). 1: It is also mixed into the output."),
			ECVF_Cheat);

		static float GInjectBurstOnSec = 1.f;
		FAutoConsoleVariableRef CVarInjectBurstOnSec(
			TEXT("au.LoudnessMonitor.Inject.BurstOnSec"),
			GInjectBurstOnSec,
			TEXT("Seconds each burst lasts in Inject.Mode 3."),
			ECVF_Cheat);

		static float GInjectBurstPeriodSec = 10.f;
		FAutoConsoleVariableRef CVarInjectBurstPeriodSec(
			TEXT("au.LoudnessMonitor.Inject.BurstPeriodSec"),
			GInjectBurstPeriodSec,
			TEXT("Seconds between burst starts in Inject.Mode 3."),
			ECVF_Cheat);

		constexpr int32 InjectChunkFrames = 1024;
#endif // UE_AUDIO_LOUDNESS_INJECTION

		static float GJumpThresholdLu = 10.f;
		FAutoConsoleVariableRef CVarJumpThresholdLu(
			TEXT("au.LoudnessMonitor.JumpThresholdLu"),
			GJumpThresholdLu,
			TEXT("LU that momentary loudness must rise above the preceding short-term loudness to count as a loudness jump."),
			ECVF_Default);

		static float GJumpFloorLufs = -20.f;
		FAutoConsoleVariableRef CVarJumpFloorLufs(
			TEXT("au.LoudnessMonitor.JumpFloorLufs"),
			GJumpFloorLufs,
			TEXT("Minimum momentary loudness (LUFS) for a rise to count as a loudness jump."),
			ECVF_Default);

		static float GJumpDebounceSec = 2.f;
		FAutoConsoleVariableRef CVarJumpDebounceSec(
			TEXT("au.LoudnessMonitor.JumpDebounceSec"),
			GJumpDebounceSec,
			TEXT("Minimum seconds between counted loudness jumps."),
			ECVF_Default);

		static float GLoudCeilingLufs = -14.f;
		FAutoConsoleVariableRef CVarLoudCeilingLufs(
			TEXT("au.LoudnessMonitor.LoudCeilingLufs"),
			GLoudCeilingLufs,
			TEXT("Short-term loudness (LUFS) above which time counts toward LoudSec."),
			ECVF_Default);

		static float GVeryLoudCeilingLufs = -10.f;
		FAutoConsoleVariableRef CVarVeryLoudCeilingLufs(
			TEXT("au.LoudnessMonitor.VeryLoudCeilingLufs"),
			GVeryLoudCeilingLufs,
			TEXT("Short-term loudness (LUFS) above which time counts toward VeryLoudSec."),
			ECVF_Default);

		FAutoConsoleCommand CCmdLoudnessMonitorDumpState(
			TEXT("au.LoudnessMonitor.DumpState"),
			TEXT("Log the live loudness reading and open segments of every audio device's loudness monitor."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				if (FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
				{
					DeviceManager->IterateOverAllDevices([](Audio::FDeviceId InDeviceId, FAudioDevice* InDevice)
					{
						const FLoudnessMonitor* Monitor = InDevice ? static_cast<FMixerDevice*>(InDevice)->GetLoudnessMonitor() : nullptr;
						if (Monitor)
						{
							UE_LOGF(LogAudioLoudnessMonitor, Display, "Audio device %u:", InDeviceId);
							Monitor->LogState();
						}
					});
				}
			}));

		constexpr int32 MaxOpenSegments = 8;
		constexpr int32 RenderBlockQueueCapacity = 128;

		// The first blocks of a segment, and the blocks around a gain change, mix audio from both sides of it: each analyzer result spans up to two blocks.
		constexpr int32 SegmentStartTransitionBlocks = 2;
		constexpr int32 GainChangeTransitionBlocks = 3;

		// Unique across monitors, so an id from a monitor replaced by a device re-init never matches a newer segment. Game thread only.
		static FLoudnessSegmentId NextSegmentId = 0;
		static std::atomic<uint32> NextInstanceId { 1 };

		// The measured source and its generation share one atomic, so the render thread never pairs one source with the other's generation.
		uint32 GetGeneration(uint32 InSelection)
		{
			return InSelection >> 1;
		}

		bool IsSubmixTapSelection(uint32 InSelection)
		{
			return (InSelection & 1) != 0;
		}

		uint32 MakeSelection(uint32 InGeneration, bool bInSubmixTap)
		{
			return (InGeneration << 1) | (bInSubmixTap ? 1u : 0u);
		}
		constexpr float PrecedingShortTermBlocks = FLoudnessSlidingWindow::NumShortTermBlocks - FLoudnessSlidingWindow::NumMomentaryBlocks;
		const double AbsoluteGateMeanSquare = BS1770::LufsToMeanSquare(BS1770::AbsoluteGateLufs);

		float LinearToDb(float InLinear)
		{
			return InLinear > 0.f ? FMath::Max(BS1770::MinLufs, ConvertToDecibels(InLinear)) : BS1770::MinLufs;
		}
	}

	class FLoudnessMonitor::FSegment
	{
	public:
		FSegment(const FLoudnessSegmentSettings& InSettings, float InBlockDurationSec)
			: BlockDurationSec(InBlockDurationSec)
			, JumpThresholdLu(InSettings.JumpThresholdLu.Get(LoudnessMonitorPrivate::GJumpThresholdLu))
			, JumpFloorLufs(InSettings.JumpFloorLufs.Get(LoudnessMonitorPrivate::GJumpFloorLufs))
			, JumpDebounceBlocks(FMath::CeilToInt64(InSettings.JumpDebounceSec.Get(LoudnessMonitorPrivate::GJumpDebounceSec) / InBlockDurationSec))
			, LoudCeilingLufs(InSettings.LoudCeilingLufs.Get(LoudnessMonitorPrivate::GLoudCeilingLufs))
			, VeryLoudCeilingLufs(InSettings.VeryLoudCeilingLufs.Get(LoudnessMonitorPrivate::GVeryLoudCeilingLufs))
			, NumTransitionBlocks(LoudnessMonitorPrivate::SegmentStartTransitionBlocks)
		{
		}

		void SetUserGain(float InLinearGain)
		{
			const float NewUserGainDb = LoudnessMonitorPrivate::LinearToDb(InLinearGain);
			if (NewUserGainDb != Summary.UserGainDb)
			{
				Summary.bUserGainChanged |= NumBlocks.Measured > 0;
				if (BlockIndex > 0)
				{
					NumTransitionBlocks = FMath::Max(NumTransitionBlocks, LoudnessMonitorPrivate::GainChangeTransitionBlocks);
				}
			}
			Summary.UserGainDb = NewUserGainDb;
			bUserGainMuted = InLinearGain <= UE_SMALL_NUMBER;
			CompensationAmplitude = bUserGainMuted ? 1.f : 1.f / InLinearGain;
			CompensationPower = static_cast<double>(CompensationAmplitude) * CompensationAmplitude;
		}

		void AddExcludedBlocks(int64 InNumBlocks)
		{
			NumBlocks.Excluded += InNumBlocks;
			// Sliding windows only ever span consecutive measured audio.
			SlidingLoudness.Reset();
		}

		void AddDroppedBlocks(int64 InNumBlocks)
		{
			// Dropped blocks still elapsed, which the jump debounce counts in blocks.
			BlockIndex += InNumBlocks;
			AddExcludedBlocks(InNumBlocks);
		}

		void ResetSlidingLoudness()
		{
			SlidingLoudness.Reset();
			NumAudibleBlocksInARow = 0;
		}

		void AddBlock(const FLoudnessBlock& InBlock, bool bInExcluded, bool bInInjected)
		{
			using namespace LoudnessMonitorPrivate;

			++BlockIndex;
			const bool bInTransition = NumTransitionBlocks > 0;
			NumTransitionBlocks = FMath::Max(0, NumTransitionBlocks - 1);
			if (bInExcluded || bUserGainMuted || bInTransition)
			{
				AddExcludedBlocks(1);
				return;
			}

			++NumBlocks.Measured;
			Summary.bIsSynthetic |= bInInjected;
			Summary.MaxPeakDb = FMath::Max(Summary.MaxPeakDb, LinearToDb(InBlock.Peak * CompensationAmplitude));
			Summary.bPeakIsTruePeak &= InBlock.bIsTruePeak;
			if (InBlock.NumClippedSamples > 0)
			{
				++NumBlocks.Clipped;
			}

			// Compensated per block, so a gain change never rescales blocks heard at the previous gain.
			const double CompensatedMeanSquare = InBlock.WeightedMeanSquare * CompensationPower;
			SlidingLoudness.AddBlock(CompensatedMeanSquare);
			NumAudibleBlocksInARow = CompensatedMeanSquare > AbsoluteGateMeanSquare ? NumAudibleBlocksInARow + 1 : 0;
			if (!SlidingLoudness.IsMomentaryValid())
			{
				return;
			}

			const double MomentaryMeanSquare = SlidingLoudness.GetMomentaryMeanSquare();
			const float MomentaryLufs = BS1770::MeanSquareToLufs(MomentaryMeanSquare);
			MomentaryHistogram.Add(MomentaryMeanSquare);
			Summary.MaxMomentaryLufs = FMath::Max(Summary.MaxMomentaryLufs, MomentaryLufs);
			if (MomentaryLufs <= BS1770::AbsoluteGateLufs)
			{
				++NumBlocks.Silent;
			}

			if (!SlidingLoudness.IsShortTermValid())
			{
				return;
			}

			const double ShortTermMeanSquare = SlidingLoudness.GetShortTermMeanSquare();
			const float ShortTermLufs = BS1770::MeanSquareToLufs(ShortTermMeanSquare);
			ShortTermHistogram.Add(ShortTermMeanSquare);
			Summary.MaxShortTermLufs = FMath::Max(Summary.MaxShortTermLufs, ShortTermLufs);

			if (ShortTermLufs > BS1770::AbsoluteGateLufs)
			{
				const int32 BucketIndex = FMath::Clamp(
					FMath::FloorToInt32((ShortTermLufs - FLoudnessSummary::ShortTermHistogramMinLufs) / FLoudnessSummary::ShortTermHistogramBucketWidthLu),
					0, FLoudnessSummary::NumShortTermHistogramBuckets - 1);
				++NumBlocks.ShortTermHistogram[BucketIndex];
			}
			if (ShortTermLufs > LoudCeilingLufs)
			{
				++NumBlocks.Loud;
			}
			if (ShortTermLufs > VeryLoudCeilingLufs)
			{
				++NumBlocks.VeryLoud;
			}

			// Short-term loudness includes the momentary window, so compare against the 2.6s that precede it. Audio after silence (a
			// loading screen, a menu) is a start, not a jump, so a jump needs a full short-term window without silent blocks.
			if (MomentaryLufs >= JumpFloorLufs && NumAudibleBlocksInARow >= FLoudnessSlidingWindow::NumShortTermBlocks)
			{
				const double PrecedingMeanSquare = FMath::Max(0.0,
					(ShortTermMeanSquare * FLoudnessSlidingWindow::NumShortTermBlocks - MomentaryMeanSquare * FLoudnessSlidingWindow::NumMomentaryBlocks) / PrecedingShortTermBlocks);
				const float PrecedingLufs = BS1770::MeanSquareToLufs(PrecedingMeanSquare);
				const float JumpLu = MomentaryLufs - PrecedingLufs;
				Summary.MaxLoudnessJumpLu = FMath::Max(Summary.MaxLoudnessJumpLu, JumpLu);
				if (JumpLu >= JumpThresholdLu && BlockIndex - LastJumpBlockIndex >= JumpDebounceBlocks)
				{
					++Summary.LoudnessJumpCount;
					LastJumpBlockIndex = BlockIndex;
				}
			}
		}

		FLoudnessSummary MakeSummary() const
		{
			// Counted in blocks and converted once, so long segments don't accumulate float rounding.
			const auto ToSeconds = [this](int64 InNumBlocks) { return static_cast<float>(InNumBlocks * static_cast<double>(BlockDurationSec)); };

			FLoudnessSummary Result = Summary;
			Result.MeasuredSec = ToSeconds(NumBlocks.Measured);
			Result.ExcludedSec = ToSeconds(NumBlocks.Excluded);
			Result.SilentSec = ToSeconds(NumBlocks.Silent);
			Result.ClippedSec = ToSeconds(NumBlocks.Clipped);
			Result.LoudSec = ToSeconds(NumBlocks.Loud);
			Result.VeryLoudSec = ToSeconds(NumBlocks.VeryLoud);
			for (int32 BucketIndex = 0; BucketIndex < FLoudnessSummary::NumShortTermHistogramBuckets; ++BucketIndex)
			{
				Result.ShortTermHistogramSec[BucketIndex] = ToSeconds(NumBlocks.ShortTermHistogram[BucketIndex]);
			}
			Result.IntegratedLufs = MomentaryHistogram.ComputeGatedLoudness();
			Result.LoudnessRangeLu = ShortTermHistogram.ComputeLoudnessRange();
			return Result;
		}

	private:
		// The meter's rounded block length, so durations don't drift at rates where 100ms is a fractional number of frames.
		const float BlockDurationSec;
		const float JumpThresholdLu;
		const float JumpFloorLufs;
		const int64 JumpDebounceBlocks;
		const float LoudCeilingLufs;
		const float VeryLoudCeilingLufs;

		FLoudnessSlidingWindow SlidingLoudness;
		int32 NumAudibleBlocksInARow = 0;
		FGatedLoudnessHistogram MomentaryHistogram;
		FLoudnessHistogram ShortTermHistogram;
		FLoudnessSummary Summary;

		struct FBlockCounts
		{
			int64 Measured = 0;
			int64 Excluded = 0;
			int64 Silent = 0;
			int64 Clipped = 0;
			int64 Loud = 0;
			int64 VeryLoud = 0;
			int64 ShortTermHistogram[FLoudnessSummary::NumShortTermHistogramBuckets] = {};
		};
		FBlockCounts NumBlocks;

		float CompensationAmplitude = 1.f;
		double CompensationPower = 1.0;
		bool bUserGainMuted = false;
		int32 NumTransitionBlocks = 0;
		int64 BlockIndex = 0;
		int64 LastJumpBlockIndex = TNumericLimits<int32>::Lowest();
	};

	struct FLoudnessMonitor::FPendingLayout
	{
		FLoudnessBlockMeter Meter;
		TArray<float> InjectScratch;
	};

	class FLoudnessMonitor::FSubmixTap : public ISubmixBufferListener
	{
	public:
		explicit FSubmixTap(FLoudnessMonitor& InMonitor)
			: Monitor(&InMonitor)
		{
		}

		void Detach()
		{
			Monitor.store(nullptr, std::memory_order_release);
		}

		virtual void OnNewSubmixBuffer(const USoundSubmix* OwningSubmix, float* AudioData, int32 NumSamples, int32 NumChannels, const int32 InSampleRate, double AudioClock) override
		{
			FLoudnessMonitor* LoudnessMonitor = Monitor.load(std::memory_order_acquire);
			if (!LoudnessMonitor)
			{
				return;
			}

			// Selection before TappedSubmix, the reverse of the order SetMeasuredSubmixTap publishes them: a submix switched away from
			// can still call back until its queued unregister runs, and must not be measured under the new generation.
			const uint32 Selection = LoudnessMonitor->RenderSelection.load(std::memory_order_acquire);
			if (LoudnessMonitorPrivate::IsSubmixTapSelection(Selection) && OwningSubmix == LoudnessMonitor->TappedSubmix.load(std::memory_order_acquire))
			{
				LoudnessMonitor->bTapBufferSinceRenderExit = true;
				LoudnessMonitor->MeasureBuffer(MakeArrayView(AudioData, NumSamples), NumChannels, false, Selection);
			}
		}

		// Keeps the submix rendering through silence so measured time stays continuous.
		virtual bool IsRenderingAudio() const override
		{
			const FLoudnessMonitor* LoudnessMonitor = Monitor.load(std::memory_order_acquire);
			return LoudnessMonitor && LoudnessMonitorPrivate::IsSubmixTapSelection(LoudnessMonitor->RenderSelection.load(std::memory_order_relaxed))
				&& LoudnessMonitor->bRenderActive.load(std::memory_order_relaxed);
		}

		virtual const FString& GetListenerName() const override
		{
			static const FString Name(TEXT("LoudnessMonitor"));
			return Name;
		}

	private:
		std::atomic<FLoudnessMonitor*> Monitor;
	};

	FLoudnessMonitor::FLoudnessMonitor(TArrayView<const EAudioMixerChannel::Type> InChannelTypes, float InSampleRate)
		: InstanceId(LoudnessMonitorPrivate::NextInstanceId.fetch_add(1, std::memory_order_relaxed))
		, SampleRate(InSampleRate)
		, Meter(InChannelTypes, InSampleRate)
		// Depends only on the sample rate, which a device swap never changes.
		, BlockDurationSec(Meter.GetNumFramesPerBlock() / InSampleRate)
		, RenderBlocks(LoudnessMonitorPrivate::RenderBlockQueueCapacity)
		, MeterNumChannels(InChannelTypes.Num())
	{
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);
#if UE_AUDIO_LOUDNESS_INJECTION
		InjectScratch.SetNumZeroed(LoudnessMonitorPrivate::InjectChunkFrames * Meter.GetNumChannels());
#endif // UE_AUDIO_LOUDNESS_INJECTION
		bTruePeakRequested.store(IsTruePeakEnabled(), std::memory_order_relaxed);
		Meter.SetTruePeakEnabled(IsTruePeakEnabled());
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FLoudnessMonitor::Tick), 0.25f);
	}

	void FLoudnessMonitor::DetachForLeak()
	{
		bRenderActive.store(false, std::memory_order_release);
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
		if (SubmixTap.IsValid())
		{
			SubmixTap->Detach();
		}
	}

	FLoudnessMonitor::~FLoudnessMonitor()
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		delete PendingLayout.exchange(nullptr, std::memory_order_acq_rel);
		delete RetiredLayout.exchange(nullptr, std::memory_order_acq_rel);

		// The submix may still hold the tap until it prunes expired listeners.
		if (SubmixTap.IsValid())
		{
			SubmixTap->Detach();
		}
	}

	TSharedRef<ISubmixBufferListener> FLoudnessMonitor::GetSubmixTap()
	{
		check(IsInGameThread());

		if (!SubmixTap.IsValid())
		{
			SubmixTap = MakeShared<FSubmixTap>(*this);
		}
		return SubmixTap.ToSharedRef();
	}

	void FLoudnessMonitor::SetMeasuredSubmixTap(const USoundSubmix* InSubmix)
	{
		check(IsInGameThread());

		if (InSubmix == TappedSubmix.load(std::memory_order_relaxed))
		{
			return;
		}

		// Blocks already completed belong to the previous source; any later ones would splice two signals into one window.
		DrainRenderBlocks();
		TappedSubmix.store(InSubmix, std::memory_order_release);
		AdvanceSelection(InSubmix != nullptr);
	}

	void FLoudnessMonitor::AdvanceSelection(bool bInSubmixTap)
	{
		using namespace LoudnessMonitorPrivate;

		const uint32 Selection = RenderSelection.load(std::memory_order_relaxed);
		RenderSelection.store(MakeSelection(GetGeneration(Selection) + 1, bInSubmixTap), std::memory_order_release);
		LiveReading.Reset();
		bLoggedTapSilent = false;
		PendingLiveReadings.Reset();
		++LiveListeners->SourceGeneration;
	}

	void FLoudnessMonitor::OnDeviceSwap(TArrayView<const EAudioMixerChannel::Type> InChannelTypes)
	{
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);

		// Built here and adopted by the render thread itself, since a render thread abandoned by a timed-out stop may still be running.
		// Freed here rather than by the render thread, if a second swap comes before the game thread's ticker.
		delete RetiredLayout.exchange(nullptr, std::memory_order_acq_rel);

		FPendingLayout* Layout = new FPendingLayout { FLoudnessBlockMeter(InChannelTypes, SampleRate), {} };
#if UE_AUDIO_LOUDNESS_INJECTION
		Layout->InjectScratch.SetNumZeroed(LoudnessMonitorPrivate::InjectChunkFrames * Layout->Meter.GetNumChannels());
#endif // UE_AUDIO_LOUDNESS_INJECTION
		delete PendingLayout.exchange(Layout, std::memory_order_acq_rel);
	}

	void FLoudnessMonitor::AdoptPendingLayout()
	{
		// Waits for the game thread to free the previously retired layout, so none is ever freed here.
		if (!PendingLayout.load(std::memory_order_relaxed) || RetiredLayout.load(std::memory_order_acquire))
		{
			return;
		}

		FPendingLayout* Layout = PendingLayout.exchange(nullptr, std::memory_order_acq_rel);
		if (!Layout)
		{
			return;
		}

		Swap(Meter, Layout->Meter);
#if UE_AUDIO_LOUDNESS_INJECTION
		Swap(InjectScratch, Layout->InjectScratch);
#endif // UE_AUDIO_LOUDNESS_INJECTION
		Meter.SetTruePeakEnabled(bTruePeakRequested.load(std::memory_order_relaxed));
		MeterNumChannels.store(Meter.GetNumChannels(), std::memory_order_relaxed);
		bBlockExcluded = false;
		bBlockInjected = false;
		// Rendering stopped for the swap, so the next block does not follow on from the last one.
		bPendingDiscontinuity = true;

		// The previous layout is freed on the game thread, not here.
		delete RetiredLayout.exchange(Layout, std::memory_order_acq_rel);
	}

	void FLoudnessMonitor::ResetSlidingLoudness()
	{
		SlidingLoudness.Reset();
		for (TPair<FLoudnessSegmentId, TUniquePtr<FSegment>>& Pair : Segments)
		{
			Pair.Value->ResetSlidingLoudness();
		}
	}

	uint32 FLoudnessMonitor::GetInstanceId() const
	{
		return InstanceId;
	}

	bool FLoudnessMonitor::IsMeasuringSubmixTap() const
	{
		return LoudnessMonitorPrivate::IsSubmixTapSelection(RenderSelection.load(std::memory_order_relaxed));
	}

	bool FLoudnessMonitor::IsEnabled()
	{
		return LoudnessMonitorPrivate::GLoudnessMonitorEnabled != 0;
	}

	bool FLoudnessMonitor::IsTruePeakEnabled()
	{
		return LoudnessMonitorPrivate::GTruePeakEnabled != 0;
	}

	void FLoudnessMonitor::OnRenderExit(TArrayView<float> InOutputBuffer, int32 InNumChannels, bool bInOutputIsNullDevice)
	{
		bOutputIsNullDevice.store(bInOutputIsNullDevice, std::memory_order_relaxed);
		AdoptPendingLayout();

		bool bInjectedAudible = false;
#if UE_AUDIO_LOUDNESS_INJECTION
		if (LoudnessMonitorPrivate::GInjectMode != 0 && LoudnessMonitorPrivate::GInjectAudible != 0 && bRenderActive.load(std::memory_order_relaxed)
			&& InNumChannels == Meter.GetNumChannels() && InOutputBuffer.Num() % InNumChannels == 0)
		{
			const int32 NumChannels = Meter.GetNumChannels();
			const int32 NumFrames = InOutputBuffer.Num() / NumChannels;
			for (int32 FrameOffset = 0; FrameOffset < NumFrames; FrameOffset += LoudnessMonitorPrivate::InjectChunkFrames)
			{
				const int32 NumChunkSamples = FMath::Min(LoudnessMonitorPrivate::InjectChunkFrames, NumFrames - FrameOffset) * NumChannels;
				bInjectedAudible |= AddInjectedSignal(InOutputBuffer.Slice(FrameOffset * NumChannels, NumChunkSamples));
			}
		}
		else if (LoudnessMonitorPrivate::GInjectMode == 0)
		{
			LastInjectMode = 0;
		}
#endif // UE_AUDIO_LOUDNESS_INJECTION

		const uint32 Selection = RenderSelection.load(std::memory_order_acquire);
		if (!LoudnessMonitorPrivate::IsSubmixTapSelection(Selection))
		{
			MeasureBuffer(InOutputBuffer, InNumChannels, bInjectedAudible, Selection);
		}
		else if (!bTapBufferSinceRenderExit && bRenderActive.load(std::memory_order_relaxed) && InNumChannels > 0)
		{
			// The tapped submix rendered nothing this callback (not loaded, or its listener not yet registered): excluded, not lost.
			AddUnmeasuredFrames(InOutputBuffer.Num() / InNumChannels);
			bTapSilent.store(true, std::memory_order_relaxed);
		}
		bTapBufferSinceRenderExit = false;
	}

	void FLoudnessMonitor::AddUnmeasuredFrames(int32 InNumFrames)
	{
		// Accounted for like dropped blocks, so segments count the time as excluded.
		NumMismatchedFrames += InNumFrames;
		const int32 NumFramesPerBlock = Meter.GetNumFramesPerBlock();
		if (const int32 NumMissedBlocks = NumMismatchedFrames / NumFramesPerBlock)
		{
			NumMismatchedFrames -= NumMissedBlocks * NumFramesPerBlock;
			NumPendingDroppedBlocks.fetch_add(NumMissedBlocks, std::memory_order_acq_rel);
		}
	}

	void FLoudnessMonitor::MeasureBuffer(TArrayView<const float> InBuffer, int32 InNumChannels, bool bInInjected, uint32 InSelection)
	{
		if (!bRenderActive.load(std::memory_order_relaxed))
		{
			return;
		}

		CSV_SCOPED_TIMING_STAT(Audio, LoudnessMonitor);
		SCOPE_CYCLE_COUNTER(STAT_AudioMixerLoudnessMonitor);

		AdoptPendingLayout();

		const uint32 Generation = LoudnessMonitorPrivate::GetGeneration(InSelection);
		Meter.SetTruePeakEnabled(bTruePeakRequested.load(std::memory_order_relaxed));
		if (Generation != MeterGeneration)
		{
			Meter.Reset();
			bBlockExcluded = false;
			bBlockInjected = false;
			NumMismatchedFrames = 0;
			MeterGeneration = Generation;
		}

		// A device swap or a submix with its own channel format would misattribute channel weights.
		const int32 NumChannels = Meter.GetNumChannels();
		if (InNumChannels != NumChannels || InBuffer.Num() % NumChannels != 0)
		{
			NumMismatchedBuffers.fetch_add(1, std::memory_order_relaxed);
			// The partial block before it is discarded with it, so no block spans the gap.
			const int32 NumPartialFrames = Meter.GetNumFramesInBlock();
			Meter.Reset();
			bBlockExcluded = false;
			bBlockInjected = false;
			bPendingDiscontinuity = true;
			AddUnmeasuredFrames(NumPartialFrames + (InNumChannels > 0 ? InBuffer.Num() / InNumChannels : 0));
			return;
		}

		const bool bExcluded = bOutputIsNullDevice.load(std::memory_order_relaxed);

#if UE_AUDIO_LOUDNESS_INJECTION
		if (LoudnessMonitorPrivate::GInjectMode != 0 && LoudnessMonitorPrivate::GInjectAudible == 0)
		{
			const int32 NumFrames = InBuffer.Num() / NumChannels;
			for (int32 FrameOffset = 0; FrameOffset < NumFrames; FrameOffset += LoudnessMonitorPrivate::InjectChunkFrames)
			{
				const int32 NumChunkSamples = FMath::Min(LoudnessMonitorPrivate::InjectChunkFrames, NumFrames - FrameOffset) * NumChannels;
				TArrayView<float> ScratchChunk = MakeArrayView(InjectScratch.GetData(), NumChunkSamples);
				FMemory::Memcpy(ScratchChunk.GetData(), InBuffer.GetData() + FrameOffset * NumChannels, NumChunkSamples * sizeof(float));
				const bool bInjected = AddInjectedSignal(ScratchChunk);
				MeasureChunk(ScratchChunk, Generation, bExcluded, bInjected);
			}
			return;
		}
#endif // UE_AUDIO_LOUDNESS_INJECTION

		MeasureChunk(InBuffer, Generation, bExcluded, bInInjected);
	}

	void FLoudnessMonitor::MeasureChunk(TArrayView<const float> InChunk, uint32 InGeneration, bool bInExcluded, bool bInInjected)
	{
		// A block can span chunks, and is excluded or synthetic if any part of it was.
		bBlockExcluded |= bInExcluded;
		bBlockInjected |= bInInjected;
		Meter.ProcessAudio(InChunk, [this, InGeneration, bInExcluded, bInInjected](const FLoudnessBlock& InBlock)
		{
			const int32 NumDroppedBefore = NumPendingDroppedBlocks.exchange(0, std::memory_order_relaxed);
			if (RenderBlocks.Enqueue(FRenderBlock { InBlock, InGeneration, bBlockExcluded || InBlock.bHasNonFinite, bBlockInjected, bPendingDiscontinuity, NumDroppedBefore }))
			{
				bPendingDiscontinuity = false;
			}
			else
			{
				NumPendingDroppedBlocks.fetch_add(NumDroppedBefore + 1, std::memory_order_relaxed);
			}
			bBlockExcluded = bInExcluded;
			bBlockInjected = bInInjected;
		});

		if (Meter.GetNumFramesInBlock() == 0)
		{
			bBlockExcluded = false;
			bBlockInjected = false;
		}
	}

#if UE_AUDIO_LOUDNESS_INJECTION
	bool FLoudnessMonitor::AddInjectedSignal(TArrayView<float> InOutChunk)
	{
		using namespace LoudnessMonitorPrivate;

		const int32 Mode = GInjectMode;
		if (Mode != LastInjectMode)
		{
			InjectPhase = 0.0;
			InjectElapsedFrames = 0;
			LastInjectMode = Mode;
		}

		const int32 NumChannels = Meter.GetNumChannels();
		const int32 NumFrames = InOutChunk.Num() / NumChannels;
		const int64 ChunkStartFrame = InjectElapsedFrames;
		InjectElapsedFrames += NumFrames;

		const int64 BurstPeriodFrames = FMath::Max<int64>(1, FMath::RoundToInt64(GInjectBurstPeriodSec * SampleRate));
		const int64 BurstOnFrames = FMath::RoundToInt64(GInjectBurstOnSec * SampleRate);

		const float Amplitude = FMath::Pow(10.f, GInjectLevelDbfs / 20.f);
		// Uniform noise scaled to the RMS of a sine with the same peak level.
		const float NoiseAmplitude = Amplitude * FMath::Sqrt(1.5f);
		const double PhaseIncrement = UE_DOUBLE_TWO_PI * FMath::Clamp(GInjectFrequencyHz, 1.f, SampleRate * 0.5f) / SampleRate;
		const int32 NumInjectedChannels = FMath::Min(NumChannels, 2);

		bool bInjected = false;
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			if (Mode == 3 && (ChunkStartFrame + Frame) % BurstPeriodFrames >= BurstOnFrames)
			{
				continue;
			}
			bInjected = true;

			float Sample;
			if (Mode == 2)
			{
				InjectNoiseState ^= InjectNoiseState << 13;
				InjectNoiseState ^= InjectNoiseState >> 17;
				InjectNoiseState ^= InjectNoiseState << 5;
				Sample = NoiseAmplitude * (static_cast<float>(InjectNoiseState) / static_cast<float>(MAX_uint32) * 2.f - 1.f);
			}
			else
			{
				Sample = Amplitude * static_cast<float>(FMath::Sin(InjectPhase));
				InjectPhase = FMath::Fmod(InjectPhase + PhaseIncrement, UE_DOUBLE_TWO_PI);
			}

			for (int32 Channel = 0; Channel < NumInjectedChannels; ++Channel)
			{
				InOutChunk[Frame * NumChannels + Channel] += Sample;
			}
		}
		return bInjected;
	}
#endif // UE_AUDIO_LOUDNESS_INJECTION

	bool FLoudnessMonitor::Tick(float InDeltaTime)
	{
		bTruePeakRequested.store(IsTruePeakEnabled(), std::memory_order_relaxed);
		delete RetiredLayout.exchange(nullptr, std::memory_order_acq_rel);
		UpdateRenderActive();
		DrainRenderBlocks();

		if (bTapSilent.exchange(false, std::memory_order_relaxed) && !bLoggedTapSilent)
		{
			bLoggedTapSilent = true;
			UE_LOGF(LogAudioLoudnessMonitor, Warning, "The measured submix delivers no audio (not loaded, or not yet rendering); that time is excluded from loudness segments.");
		}

		if (PendingLiveReadings.IsEmpty() || !IsEnabled())
		{
			PendingLiveReadings.Reset();
			return true;
		}

		// Only from the ticker, never from an API call, so a listener can't reenter a drain or a source switch. Nothing of this
		// monitor is touched after the first broadcast: a listener can tear down the device, which deletes the monitor but not the
		// shared delegate, whose own bookkeeping handles listeners removed mid-broadcast.
		const TSharedRef<FLiveListeners> Listeners = LiveListeners;
		TArray<FLoudnessLiveReading>& Readings = Listeners->BroadcastReadings;
		Swap(Readings, PendingLiveReadings);
		const uint32 SourceGeneration = Listeners->SourceGeneration;
		for (const FLoudnessLiveReading& Reading : Readings)
		{
			Listeners->Delegate.Broadcast(Reading);
			// Stops if the monitor was deleted, or a listener switched the measured source.
			if (Listeners.IsUnique() || Listeners->SourceGeneration != SourceGeneration)
			{
				break;
			}
		}
		Readings.Reset();
		return true;
	}

	void FLoudnessMonitor::AccountForDroppedBlocks(int32 InNumDroppedBlocks)
	{
		// Accounted for where they were lost, so no sliding window spans the gap.
		SlidingLoudness.Reset();
		for (TPair<FLoudnessSegmentId, TUniquePtr<FSegment>>& Pair : Segments)
		{
			Pair.Value->AddDroppedBlocks(InNumDroppedBlocks);
		}
	}

	void FLoudnessMonitor::UpdateRenderActive()
	{
		// Turning measurement off drops open segments, so re-enabling never resumes one across the gap.
		if (!IsEnabled())
		{
			Segments.Reset();
			PendingLiveReadings.Reset();
			LiveListeners->Delegate.Clear();
			++LiveListeners->SourceGeneration;
		}

		const bool bShouldBeActive = IsEnabled() && (Segments.Num() > 0 || LiveListeners->Delegate.IsBound());
		if (bShouldBeActive == bRenderActive.load(std::memory_order_relaxed))
		{
			return;
		}

		if (bShouldBeActive)
		{
			// Discard anything measured before this activation; the render thread resets its meter when it sees the new generation.
			AdvanceSelection(IsMeasuringSubmixTap());
		}
		else
		{
			LiveReading.Reset();
		}
		bRenderActive.store(bShouldBeActive, std::memory_order_relaxed);
	}

	void FLoudnessMonitor::DrainRenderBlocks()
	{
		if (RenderBlocks.IsEmpty() && NumPendingDroppedBlocks.load(std::memory_order_relaxed) == 0)
		{
			return;
		}

		CSV_SCOPED_TIMING_STAT(Audio, LoudnessMonitorDrain);
		SCOPE_CYCLE_COUNTER(STAT_AudioMixerLoudnessMonitorDrain);

		FRenderBlock RenderBlock;
		TOptional<FLoudnessLiveReading> LatestReading;
		while (RenderBlocks.Dequeue(RenderBlock))
		{
			const uint32 CurrentGeneration = LoudnessMonitorPrivate::GetGeneration(RenderSelection.load(std::memory_order_acquire));
			if (CurrentGeneration != DrainedGeneration)
			{
				ResetSlidingLoudness();
				DrainedGeneration = CurrentGeneration;
			}
			if (RenderBlock.Generation != CurrentGeneration)
			{
				continue;
			}

			if (RenderBlock.NumDroppedBefore > 0)
			{
				AccountForDroppedBlocks(RenderBlock.NumDroppedBefore);
			}
			if (RenderBlock.bDiscontinuity)
			{
				ResetSlidingLoudness();
			}

			if (RenderBlock.bExcluded)
			{
				SlidingLoudness.Reset();
				LiveReading.Reset();
			}
			else
			{
				SlidingLoudness.AddBlock(RenderBlock.Block.WeightedMeanSquare);
			}

			for (TPair<FLoudnessSegmentId, TUniquePtr<FSegment>>& Pair : Segments)
			{
				Pair.Value->AddBlock(RenderBlock.Block, RenderBlock.bExcluded, RenderBlock.bInjected);
			}

			if (!RenderBlock.bExcluded && SlidingLoudness.IsMomentaryValid() && bRenderActive.load(std::memory_order_relaxed))
			{
				FLoudnessLiveReading Reading;
				Reading.MomentaryLufs = BS1770::MeanSquareToLufs(SlidingLoudness.GetMomentaryMeanSquare());
				Reading.ShortTermLufs = SlidingLoudness.IsShortTermValid() ? BS1770::MeanSquareToLufs(SlidingLoudness.GetShortTermMeanSquare()) : BS1770::MinLufs;
				Reading.PeakDb = LoudnessMonitorPrivate::LinearToDb(RenderBlock.Block.Peak);
				Reading.bPeakIsTruePeak = RenderBlock.Block.bIsTruePeak;
				LiveReading = Reading;
				LatestReading = Reading;
				if (LiveListeners->Delegate.IsBound() && PendingLiveReadings.Num() < LoudnessMonitorPrivate::RenderBlockQueueCapacity)
				{
					PendingLiveReadings.Add(Reading);
				}
			}
		}

		// Blocks dropped after the last one that made it into the queue. If older blocks were queued meanwhile, the count waits for
		// the next drain, or rides on the next block, so it is still accounted for after them.
		// Checked empty first: a block enqueued after this check takes the count itself, so it is never accounted for late.
		if (RenderBlocks.IsEmpty())
		{
			if (const int32 NumDroppedBlocks = NumPendingDroppedBlocks.exchange(0, std::memory_order_acq_rel))
			{
				AccountForDroppedBlocks(NumDroppedBlocks);
			}
		}

		if (LatestReading.IsSet())
		{
			CSV_CUSTOM_STAT(Audio, LoudnessMomentaryLufs, LatestReading->MomentaryLufs, ECsvCustomStatOp::Set);
			CSV_CUSTOM_STAT(Audio, LoudnessShortTermLufs, LatestReading->ShortTermLufs, ECsvCustomStatOp::Set);
		}
	}

	FLoudnessSegmentId FLoudnessMonitor::BeginSegment(const FLoudnessSegmentSettings& InSettings)
	{
		check(IsInGameThread());
		LLM_SCOPE_BYTAG(Audio_LoudnessMonitor);

		if (!IsEnabled())
		{
			return INDEX_NONE;
		}

		// Blocks already queued were rendered before this segment began. Drained before the limit check, since a live-reading callback can open segments during the drain.
		DrainRenderBlocks();
		if (!ensureMsgf(Segments.Num() < LoudnessMonitorPrivate::MaxOpenSegments, TEXT("Too many open loudness segments (%d); a caller is likely not ending its segments"), Segments.Num()))
		{
			return INDEX_NONE;
		}

		const FLoudnessSegmentId SegmentId = LoudnessMonitorPrivate::NextSegmentId++;
		Segments.Add(SegmentId, MakeUnique<FSegment>(InSettings, BlockDurationSec));
		UpdateRenderActive();
		return SegmentId;
	}

	TOptional<FLoudnessSummary> FLoudnessMonitor::CheckpointSegment(FLoudnessSegmentId InSegmentId)
	{
		check(IsInGameThread());

		if (!IsEnabled())
		{
			return {};
		}

		DrainRenderBlocks();
		if (const TUniquePtr<FSegment>* Segment = Segments.Find(InSegmentId))
		{
			return (*Segment)->MakeSummary();
		}
		return {};
	}

	TOptional<FLoudnessSummary> FLoudnessMonitor::EndSegment(FLoudnessSegmentId InSegmentId)
	{
		check(IsInGameThread());

		DrainRenderBlocks();
		TUniquePtr<FSegment> Segment;
		if (!Segments.RemoveAndCopyValue(InSegmentId, Segment))
		{
			return {};
		}

		UpdateRenderActive();
		// Turning measurement off drops open segments rather than reporting a partial result.
		if (!IsEnabled())
		{
			return {};
		}
		return Segment->MakeSummary();
	}

	void FLoudnessMonitor::SetSegmentUserGain(FLoudnessSegmentId InSegmentId, float InLinearGain)
	{
		check(IsInGameThread());

		// Blocks rendered before the change were heard at the previous gain.
		DrainRenderBlocks();
		if (const TUniquePtr<FSegment>* Segment = Segments.Find(InSegmentId))
		{
			(*Segment)->SetUserGain(InLinearGain);
		}
	}

	int32 FLoudnessMonitor::GetNumOpenSegments() const
	{
		return Segments.Num();
	}

	FDelegateHandle FLoudnessMonitor::AddLiveReadingListener(FOnLoudnessLiveReading::FDelegate&& InDelegate)
	{
		check(IsInGameThread());

		if (!IsEnabled())
		{
			return FDelegateHandle();
		}

		const FDelegateHandle Handle = LiveListeners->Delegate.Add(MoveTemp(InDelegate));
		UpdateRenderActive();
		return Handle;
	}

	void FLoudnessMonitor::RemoveLiveReadingListener(FDelegateHandle InHandle)
	{
		check(IsInGameThread());

		LiveListeners->Delegate.Remove(InHandle);
		UpdateRenderActive();
	}

	TOptional<FLoudnessLiveReading> FLoudnessMonitor::GetLiveReading() const
	{
		return IsEnabled() ? LiveReading : TOptional<FLoudnessLiveReading>();
	}

	void FLoudnessMonitor::LogState() const
	{
		UE_LOGF(LogAudioLoudnessMonitor, Display, "  Enabled=%d TruePeak=%d SubmixTap=%d RenderActive=%d Channels=%d SampleRate=%.0f OpenSegments=%d LiveListeners=%d MismatchedBuffers=%d",
			IsEnabled() ? 1 : 0, IsTruePeakEnabled() ? 1 : 0, IsMeasuringSubmixTap() ? 1 : 0, bRenderActive.load() ? 1 : 0, MeterNumChannels.load(std::memory_order_relaxed), SampleRate, Segments.Num(), LiveListeners->Delegate.IsBound() ? 1 : 0, NumMismatchedBuffers.load());

		if (LiveReading.IsSet())
		{
			UE_LOGF(LogAudioLoudnessMonitor, Display, "  Live: Momentary=%.1f LUFS ShortTerm=%.1f LUFS Peak=%.1f %ls",
				LiveReading->MomentaryLufs, LiveReading->ShortTermLufs, LiveReading->PeakDb, LiveReading->bPeakIsTruePeak ? TEXT("dBTP") : TEXT("dBFS"));
		}

		for (const TPair<FLoudnessSegmentId, TUniquePtr<FSegment>>& Pair : Segments)
		{
			const FLoudnessSummary Summary = Pair.Value->MakeSummary();
			UE_LOGF(LogAudioLoudnessMonitor, Display, "  Segment %d: Measured=%.1fs Excluded=%.1fs Integrated=%.1f LUFS LRA=%.1f LU MaxShortTerm=%.1f Jumps=%d MaxPeak=%.1f dB Clipped=%.1fs UserGain=%.1f dB",
				Pair.Key, Summary.MeasuredSec, Summary.ExcludedSec, Summary.IntegratedLufs.Get(BS1770::MinLufs), Summary.LoudnessRangeLu.Get(0.f),
				Summary.MaxShortTermLufs, Summary.LoudnessJumpCount, Summary.MaxPeakDb, Summary.ClippedSec, Summary.UserGainDb);
		}
	}
}
