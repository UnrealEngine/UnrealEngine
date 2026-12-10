// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataProviders/AudioDataProviderBase.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "DataSources/AudioToolkitLoudnessValues.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Templates/UniquePtr.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace Audio
{
	class FEnvelopeFollower;
	class FLKFSAnalyzer;
}

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Loudness from samples, for loudness meters. Register it with AddStreamReceiver on an FAudioToolkitSamplesDataProvider:
	 * the analysis keeps state across deliveries, so it must see each sample once. Measures the way the mixer does for the
	 * Audio Insights loudness meter: Audio::FLKFSAnalyzer for the LUFS values and loudness range, and an
	 * Audio::FEnvelopeFollower in true peak mode for the true peak. Channels are weighted in the mixer's channel order (FL,
	 * FR, FC, LFE, SL, SR, BL, BR). Delivers once per delivery of new samples; an empty stream view (the stream started over
	 * or ended, which includes a source dropping samples) drops the analysis and delivers the empty result.
	 */
	class FAudioToolkitLoudnessProvider
		: public IAudioDataReceiver<FAudioToolkitFixedSampledSequenceView>
		, public TAudioDataValueProviderBase<FAudioToolkitLoudnessValues>
	{
	public:
		UE_API FAudioToolkitLoudnessProvider();

		UE_API virtual ~FAudioToolkitLoudnessProvider();

		// Drops the analysis and delivers the empty result, so the analysis time and the integrated loudness start over. Call it
		// on the thread the upstream provider delivers on: the game thread for an FAudioToolkitSamplesDataProvider.
		UE_API void Reset();

		// IAudioDataReceiver interface overrides
		UE_API virtual void SetData(const FAudioToolkitFixedSampledSequenceView& InData) override;

		// IAudioDataProviderHandle interface overrides
		// A transform node driven by its upstream provider; it has no polling of its own, so Start/Stop are no-ops.
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		// Returns the most recently delivered values. Empty before the first delivery.
		virtual const FAudioToolkitLoudnessValues& GetLatestData() const override { return LatestValues; }

	private:
		// Starts the analysis over at the given format; the analyzer takes its format at construction.
		void StartAnalysis(uint32 InNumChannels, uint32 InSampleRate);

		// Runs InData through the analysis and updates LatestValues.
		void Analyze(const FAudioToolkitFixedSampledSequenceView& InData);

		void DeliverLatestValues();

		TUniquePtr<::Audio::FLKFSAnalyzer> LKFSAnalyzer;
		TUniquePtr<::Audio::FEnvelopeFollower> TruePeakFollower;

		// Scratch for the true peak follower's per-sample output, kept to avoid an allocation per delivery.
		TArray<float> TruePeakEnvelope;

		// Format of the running analysis; 0 when there is none.
		uint32 AnalysisNumChannels = 0;
		uint32 AnalysisSampleRate = 0;

		int64 NumAnalyzedFrames = 0;

		FAudioToolkitLoudnessValues LatestValues;
	};
}

#undef UE_API
