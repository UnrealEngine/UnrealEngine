// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DSP/AlignedBuffer.h"
#include "DataProviders/AudioDataProviderBase.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "DataSources/AudioToolkitSpectrumFrame.h"
#include "Interfaces/IAudioDataReceiver.h"
#include "Settings/AudioToolkitSpectrumDataProviderSettings.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace Audio
{
	class FConstantQAnalyzer;
	class FWindow;
	class IFFTAlgorithm;
}

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Turns samples into spectrum frames with SignalProcessing: Audio::IFFTAlgorithm for FFT, Audio::FConstantQAnalyzer for constant-Q.
	 * Register it with a samples provider as a stream receiver (AddStreamReceiver), so it reads every sample once.
	 * It fans each frame out to its own receivers.
	 * A cross-thread receiver's inbox queues every frame; read it until ReadLatestFromInbox returns false.
	 * A removed or orphaned inbox reads an empty frame after its queued frames.
	 *
	 * Framed like the AudioWidgets analyzers: the channels are summed to mono and scaled by 1 / sqrt(channel count).
	 * A ChannelIndex setting analyzes that one channel instead, so one provider per channel gives per-channel spectra.
	 * A frame analyzes the FFT size of samples starting every analysis period, counted from the first sample.
	 * A read of any size gives every frame it completes, in order, in the same call.
	 * FFT frames hold the bins from 0 Hz to Nyquist and are timed by their first sample, with the period rounded up.
	 * Constant-Q frames hold one value per band and are timed by their middle sample, with the period rounded to nearest.
	 * Neither applies window compensation; each frame carries the gain for it (WindowPowerGain).
	 *
	 * An empty view, a sample rate or channel count change, a settings change and Reset start over.
	 * Each sends an empty frame, unless the last frame sent was already empty.
	 * Lives in the Core module, so pure-Slate applications can use it.
	 */
	class FAudioToolkitSpectrumDataProvider
		: public IAudioDataReceiver<FAudioToolkitFixedSampledSequenceView>
		, public TAudioDataValueProviderBase<FAudioToolkitSpectrumFrame>
	{
	public:
		UE_API FAudioToolkitSpectrumDataProvider();
		UE_API explicit FAudioToolkitSpectrumDataProvider(const FAudioToolkitSpectrumDataProviderSettings& InSettings);
		UE_API virtual ~FAudioToolkitSpectrumDataProvider();

		// Applies new analysis settings.
		// A change starts the analysis over and sends an empty frame.
		// Call on the thread the upstream provider delivers on.
		UE_API void SetSettings(const FAudioToolkitSpectrumDataProviderSettings& InSettings);

		const FAudioToolkitSpectrumDataProviderSettings& GetSettings() const { return Settings; }

		// Starts the analysis over and sends an empty frame.
		// Call on the thread the upstream provider delivers on.
		UE_API void Reset();

		// IAudioDataReceiver interface overrides
		// Each view holds the samples that follow the previous one, as a stream receiver (AddStreamReceiver) gets them.
		UE_API virtual void SetData(const FAudioToolkitFixedSampledSequenceView& InData) override;

		// IAudioDataProviderHandle interface overrides
		// Driven by its upstream provider, so Start and Stop do nothing.
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		// Returns the most recently sent frame; empty before the first one.
		virtual const FAudioToolkitSpectrumFrame& GetLatestData() const override { return LatestFrame; }

	protected:
		// TAudioDataProviderBase overrides
		UE_API virtual void OnReceiverRemoving(IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry) override;

	private:
		// Drops the analysis state, so the next samples build a new analyzer for their format.
		void StartOver();

		// Builds the analyzer for the current format and settings, and its center frequencies.
		void CreateAnalyzer();
		void CreateFFTAnalyzer();
		void CreateConstantQAnalyzer();

		// Analyzes one window of NumWindowSamples mono samples into FrameValues; false when nothing was analyzed.
		bool AnalyzeWindow(const float* InWindow);

		// Appends the analyzed channel of the read, or its mix down to mono, to the pending samples.
		void AppendMono(const FAudioToolkitFixedSampledSequenceView& InData);

		// Analyzes every frame the pending samples complete, sending each one.
		void AnalyzePendingFrames();

		// Sends an empty frame, unless the last frame sent was already empty.
		void PublishEmptyFrame();

		// Sends LatestFrame to every receiver.
		void Publish();

		FAudioToolkitSpectrumDataProviderSettings Settings;

		// FFT: the transform, its window and one frame's buffers.
		// FFTPowerScale undoes the transform's own power scaling, as the AudioWidgets FFT analyzer does.
		TUniquePtr<::Audio::IFFTAlgorithm> FFT;
		TUniquePtr<::Audio::FWindow> Window;
		::Audio::FAlignedFloatBuffer WindowedSamples;
		::Audio::FAlignedFloatBuffer ComplexSpectrum;
		float FFTPowerScale = 1.0f;

		// Constant-Q.
		TUniquePtr<::Audio::FConstantQAnalyzer> ConstantQAnalyzer;
		TSharedPtr<const TArray<float>> CenterFrequencies;

		// Format the analyzer was built for; 0 while there is none.
		uint32 SampleRate = 0;
		uint32 NumChannels = 0;

		int32 NumWindowSamples = 0;
		int32 NumHopFrames = 0;

		// Added to a frame's first sample time: half a window for constant-Q, none for FFT.
		double TimestampOffsetSeconds = 0.0;

		// The window compensation gain each frame carries, for the window and size the analyzer was built with.
		float WindowPowerGain = 1.0f;

		bool bLogSpacedFrequencies = false;

		// Mono samples not yet behind the next frame's start.
		// The first holds sample index PendingStartIndex.
		TArray<float> PendingSamples;
		int64 PendingStartIndex = 0;

		// Index of the first sample of the next frame, counted from the start of the analysis.
		int64 NextFrameStartIndex = 0;

		// Changes on each analysis pass and each start over, so a pass can tell when a receiver ran another one inside it.
		uint32 AnalysisPassSerial = 0;

		// Changes on each publish, so a publish can tell when a receiver published a newer frame inside it.
		uint32 NumPublishes = 0;

		// The missing channel last warned about, kept when the analysis starts over.
		int32 WarnedChannelIndex = INDEX_NONE;
		uint32 WarnedNumChannels = 0;

		TArray<float> FrameValues;
		FAudioToolkitSpectrumFrame LatestFrame;
	};
}

#undef UE_API
