// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoudnessBlockMeter.h"

#include "DSP/AudioChannelUtils.h"
#include "DSP/FloatArrayMath.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace Audio
{
	namespace LoudnessBlockMeterPrivate
	{
		// Longer than the true-peak FIR history, which restarts from zeros and would otherwise report a transient that is not in the audio.
		constexpr int32 TruePeakWarmupFrames = 32;


		FLKFSAnalyzerSettings MakeAnalyzerSettings()
		{
			// One result per 100ms block, analyzed over that block alone. Momentary, short-term and integrated loudness are built
			// from the blocks by the monitor, so the analyzer keeps no longer history.
			FLKFSAnalyzerSettings Settings;
			Settings.AnalysisPeriod = FLoudnessBlockMeter::BlockDurationSec;
			Settings.AnalysisWindowDuration = FLoudnessBlockMeter::BlockDurationSec;
			Settings.ShortTermLoudnessDuration = FLoudnessBlockMeter::BlockDurationSec;
			Settings.IntegratedLoudnessDuration = FLoudnessBlockMeter::BlockDurationSec;
			Settings.IntegratedLoudnessAnalysisPeriod = FLoudnessBlockMeter::BlockDurationSec;
			return Settings;
		}
	}

	FLoudnessBlockMeter::FLoudnessBlockMeter(TArrayView<const EAudioMixerChannel::Type> InChannelTypes, float InSampleRate)
		: NumChannels(InChannelTypes.Num())
		, SampleRate(InSampleRate)
		, Analyzer(InChannelTypes.Num(), InSampleRate, LoudnessBlockMeterPrivate::MakeAnalyzerSettings())
		, TruePeak(InChannelTypes.Num())
		, TruePeakWarmupFramesLeft(LoudnessBlockMeterPrivate::TruePeakWarmupFrames)
	{
		check(NumChannels > 0);
		Analyzer.SetChannelWeights(ChannelUtils::GetChannelWeights(InChannelTypes));

		// The analyzer's results overlap, so a zeroed non-finite sample also reaches every result whose FFT window covers it.
		const int32 NumWindowFrames = LoudnessBlockMeterPrivate::MakeAnalyzerSettings().LoudnessAnalyzerSettings.FFTSize;
		NumResultsSpannedByOneSample = FMath::DivideAndRoundUp(NumWindowFrames, FMath::Max(1, GetNumFramesPerBlock())) + 1;
		SanitizedScratch.SetNumZeroed(MaxChunkFrames * NumChannels);

		// Produce one result off the render thread, so the result storage is allocated before measurement starts.
		const int32 NumWarmupFrames = NumWindowFrames + 2 * GetNumFramesPerBlock();
		for (int32 FrameOffset = 0; FrameOffset < NumWarmupFrames; FrameOffset += MaxChunkFrames)
		{
			AnalyzerResults.Reset();
			Analyzer.Analyze(MakeArrayView(SanitizedScratch.GetData(), FMath::Min(MaxChunkFrames, NumWarmupFrames - FrameOffset) * NumChannels), AnalyzerResults);
		}
		AnalyzerResults.Reset();
		Analyzer.Reset();
	}

	void FLoudnessBlockMeter::Reset()
	{
		Analyzer.Reset();
		NumFramesInBlock = 0;
		NumTaintedResultsLeft = 0;
		CurrentBlock = FLoudnessBlock();
		bCurrentBlockIsTruePeak = true;
		TruePeak.Reset();
		TruePeakWarmupFramesLeft = LoudnessBlockMeterPrivate::TruePeakWarmupFrames;
	}

	void FLoudnessBlockMeter::ProcessAudio(TArrayView<const float> InInterleavedAudio, TFunctionRef<void(const FLoudnessBlock&)> InOnBlock)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FLoudnessBlockMeter::ProcessAudio);

		check(InInterleavedAudio.Num() % NumChannels == 0);

		const int32 NumFrames = InInterleavedAudio.Num() / NumChannels;
		for (int32 FrameOffset = 0; FrameOffset < NumFrames; FrameOffset += MaxChunkFrames)
		{
			const int32 NumChunkFrames = FMath::Min(NumFrames - FrameOffset, MaxChunkFrames);
			const float* ChunkFrames = InInterleavedAudio.GetData() + FrameOffset * NumChannels;
			ProcessChunk(ChunkFrames, NumChunkFrames);
			NumFramesInBlock += NumChunkFrames;

			// A non-finite sample is zeroed before analysis rather than left in the analyzer's window, where it would spoil later blocks.
			TArrayView<const float> AnalyzedChunk = MakeArrayView(ChunkFrames, NumChunkFrames * NumChannels);
			if (CurrentBlock.bHasNonFinite)
			{
				for (int32 SampleIndex = 0; SampleIndex < AnalyzedChunk.Num(); ++SampleIndex)
				{
					SanitizedScratch[SampleIndex] = FMath::IsFinite(AnalyzedChunk[SampleIndex]) ? AnalyzedChunk[SampleIndex] : 0.f;
				}
				AnalyzedChunk = MakeArrayView(SanitizedScratch.GetData(), AnalyzedChunk.Num());
			}

			AnalyzerResults.Reset();
			Analyzer.Analyze(AnalyzedChunk, AnalyzerResults);

			// A block's energy comes from the analyzer's window, which trails the input slightly; its peak covers the input since the
			// previous block. Every chunk is shorter than a block, so at most one completes per chunk.
			for (const FLKFSResult& Result : AnalyzerResults.GetLoudnessResults())
			{
				CurrentBlock.WeightedMeanSquare = Result.Energy;
				const bool bHeldNonFinite = CurrentBlock.bHasNonFinite || !FMath::IsFinite(Result.Energy);
				CurrentBlock.bHasNonFinite = bHeldNonFinite || NumTaintedResultsLeft > 0;
				NumTaintedResultsLeft = bHeldNonFinite ? NumResultsSpannedByOneSample : FMath::Max(0, NumTaintedResultsLeft - 1);
				CurrentBlock.bIsTruePeak = bCurrentBlockIsTruePeak;
				InOnBlock(CurrentBlock);

				CurrentBlock = FLoudnessBlock();
				bCurrentBlockIsTruePeak = true;
				NumFramesInBlock = 0;
			}
		}
	}

	void FLoudnessBlockMeter::ProcessChunk(const float* InFrames, int32 InNumFrames)
	{
		const int32 NumSamples = InNumFrames * NumChannels;
		bool bChunkHasNonFinite = false;
		for (int32 SampleIndex = 0; SampleIndex < NumSamples; ++SampleIndex)
		{
			const float Sample = InFrames[SampleIndex];
			CurrentBlock.NumClippedSamples += FMath::Abs(Sample) > 1.f ? 1 : 0;
			bChunkHasNonFinite |= !FMath::IsFinite(Sample);
		}
		CurrentBlock.bHasNonFinite |= bChunkHasNonFinite;

		if (!bTruePeakEnabled)
		{
			bCurrentBlockIsTruePeak = false;
			CurrentBlock.Peak = FMath::Max(CurrentBlock.Peak, ArrayMaxAbsValue(MakeArrayView(InFrames, NumSamples)));
			return;
		}

		if (bChunkHasNonFinite)
		{
			// The FIR history would carry the non-finite sample into the next block.
			TruePeak.Reset();
			TruePeakWarmupFramesLeft = LoudnessBlockMeterPrivate::TruePeakWarmupFrames;
			return;
		}

		// The filter keeps running through warmup so its history fills; only its output is not trusted yet.
		const int32 NumWarmupFrames = FMath::Min(TruePeakWarmupFramesLeft, InNumFrames);
		TruePeakWarmupFramesLeft -= NumWarmupFrames;
		if (NumWarmupFrames > 0)
		{
			bCurrentBlockIsTruePeak = false;
			CurrentBlock.Peak = FMath::Max(CurrentBlock.Peak, ArrayMaxAbsValue(MakeArrayView(InFrames, NumWarmupFrames * NumChannels)));
			TruePeak.ProcessAudioMax(InFrames, NumWarmupFrames);
		}
		if (InNumFrames > NumWarmupFrames)
		{
			CurrentBlock.Peak = FMath::Max(CurrentBlock.Peak, TruePeak.ProcessAudioMax(InFrames + NumWarmupFrames * NumChannels, InNumFrames - NumWarmupFrames));
		}
	}

	void FLoudnessBlockMeter::SetTruePeakEnabled(bool bInEnabled)
	{
		if (bInEnabled != bTruePeakEnabled)
		{
			// Oversampling history from before a disabled stretch would produce a spurious peak.
			TruePeak.Reset();
			TruePeakWarmupFramesLeft = LoudnessBlockMeterPrivate::TruePeakWarmupFrames;
			bTruePeakEnabled = bInEnabled;
		}
	}
}
