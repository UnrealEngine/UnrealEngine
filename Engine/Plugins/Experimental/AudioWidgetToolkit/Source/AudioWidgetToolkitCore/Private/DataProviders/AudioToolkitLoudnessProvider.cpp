// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitLoudnessProvider.h"

#include "DSP/Dsp.h"
#include "DSP/EnvelopeFollower.h"
#include "DSP/FloatArrayMath.h"
#include "DSP/LKFSAnalyzer.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Audio::WidgetToolkit
{
	namespace AudioToolkitLoudnessProviderPrivate
	{
		// Silence measures as minus infinity, which a display cannot show.
		TOptional<float> MakeMeasuredLoudness(float InLoudness)
		{
			return FMath::IsFinite(InLoudness) ? TOptional<float>(InLoudness) : TOptional<float>();
		}
	}

	FAudioToolkitLoudnessProvider::FAudioToolkitLoudnessProvider() = default;

	FAudioToolkitLoudnessProvider::~FAudioToolkitLoudnessProvider() = default;

	void FAudioToolkitLoudnessProvider::Reset()
	{
		// Reset in place, the analyzers keep their format and measure as if newly built, without allocating.
		if (LKFSAnalyzer.IsValid())
		{
			LKFSAnalyzer->Reset();
			TruePeakFollower->Reset();
		}

		NumAnalyzedFrames = 0;

		LatestValues = FAudioToolkitLoudnessValues();

		DeliverLatestValues();
	}

	void FAudioToolkitLoudnessProvider::SetData(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		if (InData.SampleData.IsEmpty() || InData.NumDimensions == 0 || InData.SampleRate == 0)
		{
			Reset();

			return;
		}

		if (InData.NumDimensions != AnalysisNumChannels || InData.SampleRate != AnalysisSampleRate)
		{
			StartAnalysis(InData.NumDimensions, InData.SampleRate);
		}

		Analyze(InData);
		DeliverLatestValues();
	}

	void FAudioToolkitLoudnessProvider::StartAnalysis(uint32 InNumChannels, uint32 InSampleRate)
	{
		const int32 NumChannels = static_cast<int32>(InNumChannels);
		const float SampleRate = static_cast<float>(InSampleRate);

		// The settings FMixerDevice measures the main submix with for the Audio Insights loudness meter.
		::Audio::FLKFSAnalyzerSettings LKFSAnalyzerSettings;
		LKFSAnalyzerSettings.IntegratedLoudnessDuration = 1800.0f; // 30 minutes
		LKFSAnalyzerSettings.bCalculateOverallLoudnessRange = true;

		LKFSAnalyzer = MakeUnique<::Audio::FLKFSAnalyzer>(NumChannels, SampleRate, LKFSAnalyzerSettings);

		TruePeakFollower = MakeUnique<::Audio::FEnvelopeFollower>(::Audio::FEnvelopeFollowerInitParams{
			.SampleRate      = SampleRate,
			.NumChannels     = NumChannels,
			.AttackTimeMsec  = 0.0f,
			.ReleaseTimeMsec = 0.0f,
			.Mode            = ::Audio::EPeakMode::TruePeak,
			.bIsAnalog       = false });

		AnalysisNumChannels = InNumChannels;
		AnalysisSampleRate = InSampleRate;
		NumAnalyzedFrames = 0;

		LatestValues = FAudioToolkitLoudnessValues();
	}

	void FAudioToolkitLoudnessProvider::Analyze(const FAudioToolkitFixedSampledSequenceView& InData)
	{
		using namespace AudioToolkitLoudnessProviderPrivate;

		// Whole frames only, so both analyzers stay channel-aligned.
		const int32 NumChannels = static_cast<int32>(AnalysisNumChannels);
		const int32 NumFrames = InData.SampleData.Num() / NumChannels;
		const TArrayView<const float> Samples = InData.SampleData.Left(NumFrames * NumChannels);

		::Audio::FLKFSAnalyzerResults LKFSResults;

		LKFSAnalyzer->Analyze(Samples, LKFSResults);

		// The analyzer measures every 100 ms, so a delivery may bring no new result; the previous values then stand.
		const TArray<::Audio::FLKFSResult>& OverallResults = LKFSResults.GetLoudnessResults();

		if (!OverallResults.IsEmpty())
		{
			const ::Audio::FLKFSResult& LatestResult = OverallResults.Last();

			LatestValues.MomentaryLoudness  = MakeMeasuredLoudness(LatestResult.Loudness);
			LatestValues.ShortTermLoudness  = MakeMeasuredLoudness(LatestResult.ShortTermLoudness);
			LatestValues.IntegratedLoudness = MakeMeasuredLoudness(LatestResult.GatedLoudness);
			LatestValues.LoudnessRange      = LatestResult.LoudnessRange;
		}

		TruePeakEnvelope.SetNumUninitialized(Samples.Num(), EAllowShrinking::No);
		TruePeakFollower->ProcessAudio(Samples.GetData(), NumFrames, TruePeakEnvelope.GetData());

		// The true peak filter's history starts from zeros, which it reads as a step and overshoots by up to 1 dB, so the first
		// frames of an analysis count with their sample peak. The filter still runs through them to fill its history.
		constexpr int64 TruePeakWarmupFrames = 32;
		const int32 NumWarmupSamples = static_cast<int32>(FMath::Clamp<int64>(TruePeakWarmupFrames - NumAnalyzedFrames, 0, NumFrames)) * NumChannels;
		const float WarmupSamplePeak = ::Audio::ArrayMaxAbsValue(Samples.Left(NumWarmupSamples));
		const float MaxTruePeak = ::Audio::ArrayMaxAbsValue(MakeArrayView(TruePeakEnvelope).RightChop(NumWarmupSamples));
		const float MaxPeak = FMath::Max(WarmupSamplePeak, MaxTruePeak);

		// Silence peaks at minus infinity; ConvertToDecibels would clamp it to a finite floor.
		LatestValues.TruePeakDb = MaxPeak > 0.0f ? TOptional<float>(::Audio::ConvertToDecibels(MaxPeak)) : TOptional<float>();

		NumAnalyzedFrames += NumFrames;
		LatestValues.AnalysisTimeSeconds = static_cast<float>(static_cast<double>(NumAnalyzedFrames) / static_cast<double>(AnalysisSampleRate));
	}

	void FAudioToolkitLoudnessProvider::DeliverLatestValues()
	{
		ForEachLiveReceiver([this](IAudioDataReceiver<FAudioToolkitLoudnessValues>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitLoudnessValues>& InEntry)
		{
			DeliverToReceiver(InReceiver, InEntry, LatestValues);
		});
	}
}
