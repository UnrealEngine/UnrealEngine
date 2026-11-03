// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioAnalysisMeasurements.h"

#include "Algo/Sort.h"
#include "AudioAnalysisTypes.h"
#include "AudioMixer.h"
#include "AudioMixerChannel.h"
#include "DSP/AudioChannelUtils.h"
#include "DSP/Dsp.h"
#include "DSP/EnvelopeFollower.h"
#include "DSP/LoudnessAnalyzer.h"
#include "DSP/WavFormatUtils.h"
#include "LKFSNRTFactory.h"
#include "OnsetNRTFactory.h"

namespace Audio::AnalysisSubsystem
{
	namespace Private
	{
		constexpr float FloorDb = FAudioAnalysisReport::FloorDb;
		constexpr float CeilingDb = -FAudioAnalysisReport::FloorDb;

		// BS.1770-4 absolute gate. WaveformAudioAnalysis::GetLUFS, which sets the stored USoundWave::LUFS, applies it to
		// the gated result too, so doing the same keeps the two in agreement.
		constexpr float AbsoluteGateLufs = -70.f;

		// EBU Tech 3342 loudness range.
		constexpr float LoudnessRangeRelativeGateLu = -20.f;
		constexpr float LoudnessRangeLowPercentile = 0.10f;
		constexpr float LoudnessRangeHighPercentile = 0.95f;

		// Frames processed between cancellation checks.
		constexpr int32 ChunkFrames = 1 << 16;

		// Longer than the true-peak interpolator's history, so its output catches up with the last input frame.
		constexpr int32 TruePeakFlushFrames = 32;

		// Below this a channel's variance is rounding error, so it counts as constant.
		constexpr double ConstantVariance = 1e-15;

		// Clamped rather than floored in linear terms, so silence reads exactly FloorDb.
		float AmplitudeToDb(double Amplitude)
		{
			return Amplitude > 0.0 ? FMath::Clamp(Audio::ConvertToDecibels(static_cast<float>(Amplitude), 0.f), FloorDb, CeilingDb) : FloorDb;
		}

		float PowerToDb(double Power)
		{
			return Power > 0.0 ? AmplitudeToDb(FMath::Sqrt(Power)) : FloorDb;
		}

		float LufsOrFloor(float Lufs)
		{
			return FMath::IsFinite(Lufs) ? FMath::Max(Lufs, FloorDb) : FloorDb;
		}

		// FMultichannelLoudnessAnalyzer weights a channel by the speaker the mixer's channel map has at its index, not by
		// the sound's own layout, so a quad file's surround pair would be weighted as center and LFE. Returns the index
		// that carries each channel's own speaker weight, for analyzing it in a wider buffer with silent gaps. Mono, stereo,
		// 5.1 and 7.1 imports already line up, and get an empty array so they're analyzed exactly as the stored LUFS was.
		TArray<int32> GetLoudnessSlots(TConstArrayView<EAudioMixerChannel::Type> Speakers)
		{
			TArray<int32> Slots;
			bool bIsIdentity = true;
			for (int32 Channel = 0; Channel < Speakers.Num(); ++Channel)
			{
				int32 Slot = INDEX_NONE;
				for (int32 Index = 0; Index < AUDIO_MIXER_MAX_OUTPUT_CHANNELS; ++Index)
				{
					EAudioMixerChannel::Type SpeakerAtIndex = EAudioMixerChannel::Unknown;
					if (ChannelUtils::GetChannelTypeAtIndex(Index, SpeakerAtIndex) && SpeakerAtIndex == Speakers[Channel])
					{
						Slot = Index;
						break;
					}
				}

				// An unknown or repeated speaker has no slot of its own, so fall back to the analyzer's weighting.
				if (Slot == INDEX_NONE || Slots.Contains(Slot))
				{
					return {};
				}
				Slots.Add(Slot);
				bIsIdentity &= (Slot == Channel);
			}
			return bIsIdentity ? TArray<int32>() : Slots;
		}

		// K-weighted energy of the whole sound in back-to-back analysis windows, the last one zero-padded and scaled back
		// to the real number of frames, so a sound of any length gets a value.
		class FUngatedLoudness
		{
		public:
			FUngatedLoudness(float SampleRate, int32 InNumChannels, const FLoudnessAnalyzerSettings& Settings)
				: Analyzer(SampleRate, Settings)
				, NumChannels(InNumChannels)
				, WindowFrames(Analyzer.GetSettings().WindowSize)
			{
				Window.SetNumZeroed(WindowFrames * NumChannels);
				ChannelEnergies.SetNumZeroed(NumChannels);
			}

			void Add(TConstArrayView<float> Interleaved)
			{
				int32 Read = 0;
				while (Read < Interleaved.Num())
				{
					const int32 NumToCopy = FMath::Min(Interleaved.Num() - Read, Window.Num() - NumWindowSamples);
					FMemory::Memcpy(Window.GetData() + NumWindowSamples, Interleaved.GetData() + Read, NumToCopy * sizeof(float));
					NumWindowSamples += NumToCopy;
					Read += NumToCopy;
					if (NumWindowSamples == Window.Num())
					{
						AnalyzeWindow();
					}
				}
			}

			float Finish(int32 NumFrames)
			{
				if (NumWindowSamples > 0)
				{
					FMemory::Memzero(Window.GetData() + NumWindowSamples, (Window.Num() - NumWindowSamples) * sizeof(float));
					AnalyzeWindow();
				}
				if (NumFrames == 0)
				{
					return FloorDb;
				}
				const float MeanEnergy = static_cast<float>(EnergyFrames / NumFrames);
				return LufsOrFloor(FLoudnessAnalyzer::ConvertPerceptualEnergyToLKFS(MeanEnergy));
			}

		private:
			void AnalyzeWindow()
			{
				// The analyzer's energy is a mean over the window.
				EnergyFrames += static_cast<double>(Analyzer.CalculatePerceptualEnergy(Window, NumChannels, TArrayView<float>(ChannelEnergies))) * WindowFrames;
				NumWindowSamples = 0;
			}

			FMultichannelLoudnessAnalyzer Analyzer;
			int32 NumChannels = 0;
			int32 WindowFrames = 0;
			TArray<float> Window;
			TArray<float> ChannelEnergies;
			int32 NumWindowSamples = 0;
			double EnergyFrames = 0.0;
		};

		struct FChannelStats
		{
			double Sum = 0.0;
			double SumOfSquares = 0.0;
			double SumOfStepSquares = 0.0;
			float MaxAbs = 0.f;
			float TruePeak = 0.f;
			float First = 0.f;
			float Last = 0.f;
		};

		// Everything gathered in one pass over the audio, a chunk at a time. The report is filled from it afterwards.
		class FChunkMeasurements
		{
		public:
			FChunkMeasurements(float SampleRate, int32 InNumChannels, TArray<int32>&& InLoudnessSlots, const FAudioAnalysisSettings& Settings, const FOnsetNRTSettings* OnsetSettings)
				: NumChannels(InNumChannels)
				, LoudnessSlots(MoveTemp(InLoudnessSlots))
				, NumLoudnessChannels(LoudnessSlots.IsEmpty() ? NumChannels : FMath::Max(LoudnessSlots) + 1)
				, LoudnessWorker(FAnalyzerNRTParameters(SampleRate, NumLoudnessChannels), LoudnessSettings)
				, UngatedLoudness(SampleRate, NumLoudnessChannels, LoudnessSettings.LoudnessAnalyzerSettings)
				, TruePeak(NumChannels)
				, SilenceThreshold(Audio::ConvertToLinear(Settings.SilenceThresholdDb))
			{
				ChannelStats.SetNum(NumChannels);
				if (Settings.bAnalyzeOnsets)
				{
					OnsetWorker = MakeUnique<FOnsetNRTWorker>(FAnalyzerNRTParameters(SampleRate, NumChannels), *OnsetSettings);
				}
			}

			void Process(TConstArrayView<float> Chunk)
			{
				const int32 NumChunkFrames = Chunk.Num() / NumChannels;

				const TConstArrayView<float> LoudnessChunk = ToLoudnessLayout(Chunk);
				LoudnessWorker.Analyze(LoudnessChunk, &LoudnessResult);
				UngatedLoudness.Add(LoudnessChunk);

				TruePeakScratch.SetNumUninitialized(Chunk.Num(), EAllowShrinking::No);
				TruePeak.ProcessAudio(Chunk.GetData(), NumChunkFrames, TruePeakScratch.GetData());

				if (OnsetWorker)
				{
					OnsetWorker->Analyze(Chunk, &OnsetResult);
				}

				for (int32 Frame = 0; Frame < NumChunkFrames; ++Frame)
				{
					AccumulateFrame(Chunk.Slice(Frame * NumChannels, NumChannels), MakeArrayView(TruePeakScratch).Slice(Frame * NumChannels, NumChannels));
				}
			}

			void Finish()
			{
				LoudnessWorker.Finalize(&LoudnessResult);
				UngatedLoudnessLufs = UngatedLoudness.Finish(NumFrames);

				TArray<float> Silence;
				Silence.SetNumZeroed(TruePeakFlushFrames * NumChannels);
				TruePeakScratch.SetNumUninitialized(Silence.Num(), EAllowShrinking::No);
				TruePeak.ProcessAudio(Silence.GetData(), TruePeakFlushFrames, TruePeakScratch.GetData());
				for (int32 SampleIndex = 0; SampleIndex < TruePeakScratch.Num(); ++SampleIndex)
				{
					FChannelStats& Stats = ChannelStats[SampleIndex % NumChannels];
					Stats.TruePeak = FMath::Max(Stats.TruePeak, TruePeakScratch[SampleIndex]);
				}

				if (OnsetWorker)
				{
					OnsetWorker->Finalize(&OnsetResult);
				}
			}

			/** Index of Channel in LoudnessResult. */
			int32 GetLoudnessSlot(int32 Channel) const
			{
				return LoudnessSlots.IsEmpty() ? Channel : LoudnessSlots[Channel];
			}

			const int32 NumChannels;
			int32 NumFrames = 0;
			const FLKFSNRTSettings LoudnessSettings{};
			FLKFSNRTResult LoudnessResult;
			float UngatedLoudnessLufs = FloorDb;
			TArray<FChannelStats> ChannelStats;
			double SumOfLeftRightProducts = 0.0;
			int32 FirstSoundFrame = INDEX_NONE;
			int32 LastSoundFrame = INDEX_NONE;
			FOnsetNRTResult OnsetResult;
			bool HasOnsets() const
			{
				return OnsetWorker.IsValid();
			}

		private:
			TConstArrayView<float> ToLoudnessLayout(TConstArrayView<float> Chunk)
			{
				if (LoudnessSlots.IsEmpty())
				{
					return Chunk;
				}

				const int32 NumChunkFrames = Chunk.Num() / NumChannels;
				LoudnessScratch.Reset();
				LoudnessScratch.SetNumZeroed(NumChunkFrames * NumLoudnessChannels);
				for (int32 Frame = 0; Frame < NumChunkFrames; ++Frame)
				{
					for (int32 Channel = 0; Channel < NumChannels; ++Channel)
					{
						LoudnessScratch[Frame * NumLoudnessChannels + LoudnessSlots[Channel]] = Chunk[Frame * NumChannels + Channel];
					}
				}
				return LoudnessScratch;
			}

			void AccumulateFrame(TConstArrayView<float> Frame, TConstArrayView<float> FrameTruePeaks)
			{
				bool bIsSound = false;
				for (int32 Channel = 0; Channel < NumChannels; ++Channel)
				{
					const float Sample = Frame[Channel];
					const float AbsSample = FMath::Abs(Sample);
					FChannelStats& Stats = ChannelStats[Channel];
					Stats.Sum += Sample;
					Stats.SumOfSquares += static_cast<double>(Sample) * Sample;
					if (NumFrames > 0)
					{
						const double Step = static_cast<double>(Sample) - Stats.Last;
						Stats.SumOfStepSquares += Step * Step;
					}
					else
					{
						Stats.First = Sample;
					}
					Stats.Last = Sample;
					Stats.MaxAbs = FMath::Max(Stats.MaxAbs, AbsSample);
					Stats.TruePeak = FMath::Max(Stats.TruePeak, FrameTruePeaks[Channel]);
					bIsSound |= (AbsSample >= SilenceThreshold);
				}

				if (NumChannels == 2)
				{
					SumOfLeftRightProducts += static_cast<double>(Frame[0]) * Frame[1];
				}

				if (bIsSound)
				{
					if (FirstSoundFrame == INDEX_NONE)
					{
						FirstSoundFrame = NumFrames;
					}
					LastSoundFrame = NumFrames;
				}
				++NumFrames;
			}

			const TArray<int32> LoudnessSlots;
			const int32 NumLoudnessChannels;
			FLKFSNRTWorker LoudnessWorker;
			FUngatedLoudness UngatedLoudness;
			TArray<float> LoudnessScratch;
			FTruePeak TruePeak;
			TArray<float> TruePeakScratch;
			TUniquePtr<FOnsetNRTWorker> OnsetWorker;
			const float SilenceThreshold;
		};

		float GetGatedLoudness(TConstArrayView<FLKFSNRTResults> Blocks, const FLKFSNRTAggregateStats* Stats)
		{
			if (Blocks.IsEmpty() || !Stats || Stats->GatedLoudness < AbsoluteGateLufs)
			{
				return FloorDb;
			}
			return LufsOrFloor(Stats->GatedLoudness);
		}

		// Short-term values whose window covers at least ShortTermSeconds of audio. Timestamps are block centers, so the
		// blocks from the first up to one at Timestamp cover (Timestamp - FirstTimestamp) plus one block length.
		TArray<float> GetFullShortTermLoudness(TConstArrayView<FLKFSNRTResults> Blocks, float ShortTermSeconds, float BlockSeconds)
		{
			constexpr float TimestampTolerance = 1e-3f;
			TArray<float> Values;
			if (!Blocks.IsEmpty())
			{
				const float FirstTimestamp = Blocks[0].Timestamp;
				for (const FLKFSNRTResults& Block : Blocks)
				{
					if (Block.Timestamp - FirstTimestamp + BlockSeconds >= ShortTermSeconds - TimestampTolerance)
					{
						Values.Add(Block.ShortTermLoudness);
					}
				}
			}
			return Values;
		}

		float GetLoudnessRange(TArray<float> ShortTermLoudness)
		{
			ShortTermLoudness.RemoveAll([](float Lufs)
			{
				return !(Lufs > AbsoluteGateLufs);
			});
			if (ShortTermLoudness.Num() < 2)
			{
				return 0.f;
			}

			double MeanEnergy = 0.0;
			for (float Lufs : ShortTermLoudness)
			{
				MeanEnergy += FMath::Pow(10.0, (Lufs + 0.691) / 10.0);
			}
			MeanEnergy /= ShortTermLoudness.Num();
			const float RelativeGate = FLoudnessAnalyzer::ConvertPerceptualEnergyToLKFS(static_cast<float>(MeanEnergy)) + LoudnessRangeRelativeGateLu;

			ShortTermLoudness.RemoveAll([RelativeGate](float Lufs)
			{
				return !(Lufs > RelativeGate);
			});
			if (ShortTermLoudness.Num() < 2)
			{
				return 0.f;
			}

			Algo::Sort(ShortTermLoudness);
			const int32 LastIndex = ShortTermLoudness.Num() - 1;
			const float Low = ShortTermLoudness[FMath::RoundToInt32(LoudnessRangeLowPercentile * LastIndex)];
			const float High = ShortTermLoudness[FMath::RoundToInt32(LoudnessRangeHighPercentile * LastIndex)];
			return High - Low;
		}

		void FillLoudness(const FChunkMeasurements& Measurements, const FAudioAnalysisSettings& Settings, FAudioAnalysisReport& OutReport)
		{
			const FLKFSNRTResult& Result = Measurements.LoudnessResult;
			const TConstArrayView<FLKFSNRTResults> Blocks = Result.GetLoudnessArray();

			OutReport.IntegratedLoudnessLufs = GetGatedLoudness(Blocks, Result.FindAggregateLoudnessStats(FLKFSNRTResult::ChannelIndexOverall));
			OutReport.UngatedLoudnessLufs = Measurements.UngatedLoudnessLufs;

			OutReport.MaxMomentaryLoudnessLufs = FloorDb;
			for (const FLKFSNRTResults& Block : Blocks)
			{
				OutReport.MaxMomentaryLoudnessLufs = FMath::Max(OutReport.MaxMomentaryLoudnessLufs, LufsOrFloor(Block.Loudness));
			}

			const TArray<float> FullShortTermLoudness = GetFullShortTermLoudness(Blocks, Measurements.LoudnessSettings.ShortTermLoudnessDuration, Measurements.LoudnessSettings.AnalysisWindowDuration);
			OutReport.MaxShortTermLoudnessLufs = FullShortTermLoudness.IsEmpty() ? OutReport.UngatedLoudnessLufs : LufsOrFloor(FMath::Max(FullShortTermLoudness));

			if (Settings.bAnalyzeLoudnessRange)
			{
				OutReport.LoudnessRangeLu = GetLoudnessRange(FullShortTermLoudness);
			}

			if (Settings.bAnalyzeLoudnessCurve && !Blocks.IsEmpty())
			{
				// Clamped in double: a long interval must not overflow int32, and past the last block it means one point.
				const double BlockSteps = FMath::RoundToDouble(static_cast<double>(Settings.LoudnessCurveIntervalSeconds) / Measurements.LoudnessSettings.AnalysisPeriod);
				const int32 BlockStep = static_cast<int32>(FMath::Clamp(BlockSteps, 1.0, static_cast<double>(Blocks.Num())));
				for (int32 BlockIndex = 0; BlockIndex < Blocks.Num(); BlockIndex += BlockStep)
				{
					const FLKFSNRTResults& Block = Blocks[BlockIndex];
					OutReport.LoudnessCurve.Add({ .TimeSeconds = Block.Timestamp, .MomentaryLufs = LufsOrFloor(Block.Loudness), .ShortTermLufs = LufsOrFloor(Block.ShortTermLoudness) });
				}
			}
		}

		void FillChannels(const FChunkMeasurements& Measurements, TConstArrayView<EAudioMixerChannel::Type> Speakers, FAudioAnalysisReport& OutReport)
		{
			const int32 NumFrames = Measurements.NumFrames;
			const int32 NumChannels = Measurements.NumChannels;
			const FLKFSNRTResult& LoudnessResult = Measurements.LoudnessResult;

			double SumOfAllSquares = 0.0;
			OutReport.SamplePeakDb = FloorDb;
			OutReport.TruePeakDb = FloorDb;
			OutReport.LoopSeamJumpDb = FloorDb;
			OutReport.Channels.Reset(NumChannels);
			for (int32 Channel = 0; Channel < NumChannels; ++Channel)
			{
				const FChannelStats& Stats = Measurements.ChannelStats[Channel];
				const int32 Slot = Measurements.GetLoudnessSlot(Channel);

				FAudioChannelAnalysis& ChannelAnalysis = OutReport.Channels.AddDefaulted_GetRef();
				ChannelAnalysis.ChannelName = NumChannels == 1 ? FName(TEXT("Mono")) : EAudioMixerChannel::ToName(Speakers[Channel]);
				ChannelAnalysis.IntegratedLoudnessLufs = GetGatedLoudness(LoudnessResult.GetChannelLoudnessArray(Slot), LoudnessResult.FindAggregateLoudnessStats(Slot));
				ChannelAnalysis.SamplePeakDb = AmplitudeToDb(Stats.MaxAbs);
				ChannelAnalysis.TruePeakDb = AmplitudeToDb(Stats.TruePeak);
				ChannelAnalysis.RmsDb = NumFrames > 0 ? AmplitudeToDb(FMath::Sqrt(Stats.SumOfSquares / NumFrames)) : FloorDb;
				ChannelAnalysis.DcOffset = NumFrames > 0 ? static_cast<float>(Stats.Sum / NumFrames) : 0.f;

				OutReport.SamplePeakDb = FMath::Max(OutReport.SamplePeakDb, ChannelAnalysis.SamplePeakDb);
				OutReport.TruePeakDb = FMath::Max(OutReport.TruePeakDb, ChannelAnalysis.TruePeakDb);
				SumOfAllSquares += Stats.SumOfSquares;

				if (NumFrames > 1)
				{
					const double RmsStep = FMath::Sqrt(Stats.SumOfStepSquares / (NumFrames - 1));
					const double SeamJump = FMath::Abs(static_cast<double>(Stats.First) - Stats.Last);
					if (RmsStep > 0.0)
					{
						OutReport.LoopSeamJumpDb = FMath::Max(OutReport.LoopSeamJumpDb, AmplitudeToDb(SeamJump / RmsStep));
					}
				}
			}
			OutReport.RmsDb = NumFrames > 0 ? AmplitudeToDb(FMath::Sqrt(SumOfAllSquares / (static_cast<double>(NumFrames) * NumChannels))) : FloorDb;
		}

		void FillSilence(const FChunkMeasurements& Measurements, float SampleRate, FAudioAnalysisReport& OutReport)
		{
			OutReport.bIsSilent = (Measurements.FirstSoundFrame == INDEX_NONE);
			OutReport.LeadingSilenceSeconds = OutReport.bIsSilent ? OutReport.DurationSeconds : Measurements.FirstSoundFrame / SampleRate;
			OutReport.TrailingSilenceSeconds = OutReport.bIsSilent ? OutReport.DurationSeconds : (Measurements.NumFrames - 1 - Measurements.LastSoundFrame) / SampleRate;
		}

		void FillStereo(const FChunkMeasurements& Measurements, FAudioAnalysisReport& OutReport)
		{
			const int32 NumFrames = Measurements.NumFrames;
			OutReport.ChannelCorrelation = 0.f;
			OutReport.SideToMidDb = FloorDb;
			if (Measurements.NumChannels != 2 || NumFrames == 0)
			{
				return;
			}

			const FChannelStats& Left = Measurements.ChannelStats[0];
			const FChannelStats& Right = Measurements.ChannelStats[1];
			const double LeftMean = Left.Sum / NumFrames;
			const double RightMean = Right.Sum / NumFrames;
			const double LeftVariance = Left.SumOfSquares / NumFrames - LeftMean * LeftMean;
			const double RightVariance = Right.SumOfSquares / NumFrames - RightMean * RightMean;
			if (LeftVariance > ConstantVariance && RightVariance > ConstantVariance)
			{
				const double Covariance = Measurements.SumOfLeftRightProducts / NumFrames - LeftMean * RightMean;
				OutReport.ChannelCorrelation = static_cast<float>(FMath::Clamp(Covariance / FMath::Sqrt(LeftVariance * RightVariance), -1.0, 1.0));
			}

			const double MidEnergy = Left.SumOfSquares + 2.0 * Measurements.SumOfLeftRightProducts + Right.SumOfSquares;
			const double SideEnergy = Left.SumOfSquares - 2.0 * Measurements.SumOfLeftRightProducts + Right.SumOfSquares;
			if (SideEnergy > 0.0)
			{
				OutReport.SideToMidDb = MidEnergy > 0.0 ? PowerToDb(SideEnergy / MidEnergy) : CeilingDb;
			}
		}

		void FillOnsets(const FChunkMeasurements& Measurements, FAudioAnalysisReport& OutReport)
		{
			if (!Measurements.HasOnsets() || !Measurements.OnsetResult.ContainsChannel(0))
			{
				return;
			}

			TArray<FOnset> Onsets = Measurements.OnsetResult.GetOnsetsForChannel(0);
			Algo::SortBy(Onsets, &FOnset::Timestamp);
			for (const FOnset& Onset : Onsets)
			{
				OutReport.OnsetTimesSeconds.Add(Onset.Timestamp);
				OutReport.OnsetStrengths.Add(Onset.Strength);
			}
		}
	}

	bool Analyze(
		TConstArrayView<float> Interleaved,
		float SampleRate,
		TConstArrayView<EAudioSpeakers> ChannelOrder,
		const FAudioAnalysisSettings& Settings,
		const FOnsetNRTSettings* OnsetSettings,
		const std::atomic<bool>& bCanceled,
		FAudioAnalysisReport& OutReport)
	{
		using namespace Private;

		const int32 NumChannels = ChannelOrder.Num();
		check(NumChannels > 0);
		check(SampleRate > 0.f);
		check(Interleaved.Num() % NumChannels == 0);
		check(!Settings.bAnalyzeOnsets || OnsetSettings);

		const int32 NumFrames = Interleaved.Num() / NumChannels;
		OutReport.SampleRate = FMath::RoundToInt32(SampleRate);
		OutReport.NumChannels = NumChannels;
		OutReport.NumFrames = NumFrames;
		OutReport.DurationSeconds = NumFrames / SampleRate;

		const TArray<EAudioMixerChannel::Type> Speakers = WavFormatUtils::SpeakersToMixerChannels(TArray<EAudioSpeakers>(ChannelOrder));
		check(Speakers.Num() == NumChannels);
		FChunkMeasurements Measurements(SampleRate, NumChannels, GetLoudnessSlots(Speakers), Settings, OnsetSettings);
		for (int32 ChunkStart = 0; ChunkStart < NumFrames; ChunkStart += ChunkFrames)
		{
			if (bCanceled.load(std::memory_order_relaxed))
			{
				return false;
			}
			const int32 NumChunkFrames = FMath::Min(ChunkFrames, NumFrames - ChunkStart);
			Measurements.Process(Interleaved.Slice(ChunkStart * NumChannels, NumChunkFrames * NumChannels));
		}
		if (bCanceled.load(std::memory_order_relaxed))
		{
			return false;
		}
		Measurements.Finish();

		FillLoudness(Measurements, Settings, OutReport);
		FillChannels(Measurements, Speakers, OutReport);
		FillSilence(Measurements, SampleRate, OutReport);
		FillStereo(Measurements, OutReport);
		FillOnsets(Measurements, OutReport);
		return true;
	}
}
