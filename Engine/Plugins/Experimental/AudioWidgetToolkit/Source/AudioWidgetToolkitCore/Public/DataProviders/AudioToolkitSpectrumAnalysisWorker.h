// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "DataProviders/AudioDataProviderBase.h"
#include "DataProviders/AudioToolkitSpectrumDataProvider.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "DataSources/AudioToolkitSpectrumFrame.h"
#include "Interfaces/IAudioDataRangeProvider.h"
#include "Tasks/Pipe.h"
#include "Templates/SharedPointer.h"

#include <atomic>

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * A spectrum frame provider for the game thread that runs its analysis on a background task pipe.
	 * It reads a samples provider through a cross-thread stream inbox, which hands over every sample once.
	 * An FAudioToolkitSpectrumDataProvider analyzes them on pipe tasks, which run one at a time and in order.
	 * Each core ticker tick sends the frames analyzed since the last tick to this provider's receivers, then queues the next analysis.
	 * Receivers, GetLatestData, SetSettings and Reset all belong to the game thread, as with a spectrum provider fed by the samples provider.
	 * Frames reach the game thread through a queued inbox of MaxQueuedFrames frames.
	 * A game thread that falls further behind than that gets the frames already queued, an empty frame, then the frames from then on.
	 * When the samples provider is destroyed, its unread samples are dropped, the analysis starts over, and the empty frame arrives within two ticks.
	 * The worker then sends nothing more; make a new one to read another samples provider.
	 * Destroy the worker outside its receivers' SetData, as Update and Publish still use it when that returns.
	 */
	class FAudioToolkitSpectrumAnalysisWorker : public TAudioDataValueProviderBase<FAudioToolkitSpectrumFrame>
	{
	public:
		// Registers with InSamplesProvider; call on the game thread.
		UE_API FAudioToolkitSpectrumAnalysisWorker(const TSharedRef<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>>& InSamplesProvider, const FAudioToolkitSpectrumDataProviderSettings& InSettings = FAudioToolkitSpectrumDataProviderSettings());

		// Stops ticking, unregisters and waits for the queued tasks; call on the game thread.
		UE_API virtual ~FAudioToolkitSpectrumAnalysisWorker();

		UE_NONCOPYABLE(FAudioToolkitSpectrumAnalysisWorker);

		// Call on the game thread.
		// Applied on the pipe once the samples already stored are analyzed with the old settings.
		// A change starts the analysis over and sends an empty frame.
		UE_API void SetSettings(const FAudioToolkitSpectrumDataProviderSettings& InSettings);

		// The settings last passed to the constructor or SetSettings.
		const FAudioToolkitSpectrumDataProviderSettings& GetSettings() const { return Settings; }

		// Call on the game thread.
		// Applied on the pipe once the samples already stored are analyzed, then starts the analysis over and sends an empty frame.
		UE_API void Reset();

		// Call on the game thread.
		// Sends the frames analyzed so far to the receivers, then queues an analysis of the samples stored since the last one.
		// The core ticker calls this every tick while the worker is started.
		UE_API void Update();

		// Call on the game thread.
		// Blocks until every queued task has run.
		UE_API void WaitForQueuedTasks();

		// IAudioDataProviderHandle interface overrides
		// Start and Stop begin and end the core ticker calls to Update.
		UE_API virtual void Start() override;
		UE_API virtual void Stop() override;

		// IAudioDataValueProvider interface overrides
		// Returns the most recently sent frame; empty before the first one.
		virtual const FAudioToolkitSpectrumFrame& GetLatestData() const override { return LatestFrame; }

	protected:
		// TAudioDataProviderBase overrides
		UE_API virtual void OnReceiverRemoving(IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry) override;

	private:
		class FSamplesInbox;
		class FFramesInbox;

		bool Tick(float InDeltaTime);

		// Call on pipe tasks only.
		// Feeds every sample stored so far to SpectrumProvider, or stops early once the worker is being destroyed.
		void AnalyzeStoredSamples();

		// Sends LatestFrame to every receiver, on the game thread.
		void Publish();

		FAudioToolkitSpectrumDataProviderSettings Settings;

		// Pipe tasks only, once constructed.
		FAudioToolkitSpectrumDataProvider SpectrumProvider;

		// Written by the samples provider and read by pipe tasks, which forward what they read to SpectrumProvider.
		TSharedRef<FSamplesInbox> SamplesInbox;

		// Written by SpectrumProvider on pipe tasks and read on the game thread, which publishes what it reads.
		TSharedRef<FFramesInbox> FramesInbox;

		TWeakPtr<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>> SamplesProvider;

		UE::Tasks::FPipe Pipe;

		// Set while an analysis task is queued and not yet started, so ticks do not pile tasks up behind a slow one.
		std::atomic<bool> bAnalysisQueued{ false };

		// Set by the destructor, so the tasks it waits for skip the samples still stored.
		std::atomic<bool> bDestroying{ false };

		FTSTicker::FDelegateHandle TickerHandle;

		FAudioToolkitSpectrumFrame LatestFrame;

		// Set while Update runs, so a receiver calling Update from SetData does nothing.
		bool bUpdating = false;

		// Set once Update finds the samples provider destroyed and queues the last analysis.
		bool bSamplesProviderGone = false;
	};
}

#undef UE_API
