// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "DataProviders/AudioDataProviderBase.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Templates/SharedPointer.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	class IAudioSampleSource;

	/**
	 * Pulls interleaved samples from an abstract IAudioSampleSource and produces a rolling window as an FAudioToolkitFixedSampledSequenceView.
	 * The window is delivered to any number of registered receivers.
	 *
	 * The delivered view is provider-owned and refreshed in place each game-thread tick.
	 * A stream receiver gets each tick's read from the source instead, whole, so every sample reaches it once.
	 */
	class FAudioToolkitSamplesDataProvider final : public TAudioDataRangeProviderBase<FAudioToolkitFixedSampledSequenceView>, public TSharedFromThis<FAudioToolkitSamplesDataProvider>
	{
	public:
		UE_API FAudioToolkitSamplesDataProvider(const TSharedRef<IAudioSampleSource>& InSource, const float InTimeWindowMs);
		UE_API virtual ~FAudioToolkitSamplesDataProvider();

		// Begins polling the source each game-thread tick.
		UE_API virtual void Start() override;

		// Stops polling. Safe to call more than once, and from a receiver's SetData, even on an empty view: called during the reset
		// of a stop, a format change or a break in the samples, it leaves that reset to reach every receiver and adds none of its own.
		UE_API virtual void Stop() override;

		// Returns the most recently generated window. Empty before the first delivery. Only safe to call on the game thread.
		virtual const FAudioToolkitFixedSampledSequenceView& GetLatestData() const override { return CurrentFullView; }

	private:
		// Which inline receivers an empty view goes to.
		enum class EEmptyViewRecipients : uint8
		{
			// Receivers borrowing the rolling window: the window buffer is about to move, the stream goes on.
			WindowReceivers,

			// Window receivers and stream receivers: the stream starts over or stops.
			AllInlineReceivers
		};

		// Game-thread tick.
		bool Tick(float InDeltaTime);

		// Lazily sizes the window buffer once the source reports a channel count and sample rate.
		bool EnsureBuffersInitialized();

		// Resizes the window buffer when the required domain changes; rebuilds from silence. No-op if size is unchanged.
		virtual void ApplyRequiredViewRange(const FAudioToolkitViewRange& InRequiredRange) override;

		// Sizes a Deferred receiver's inbox ring to the delivered range at the current format.
		virtual void SizeInbox(TAudioDataChannel<FAudioToolkitFixedSampledSequenceView>& InInbox, const FAudioToolkitViewRange& InRange) override;

		// Sizes a stream receiver's inbox to a fixed backlog at the current format.
		virtual bool SizeStreamInbox(TAudioDataChannel<FAudioToolkitFixedSampledSequenceView>& InInbox) override;

		// Re-sizes every Deferred inbox. Called once the source format is known.
		void SizeAllInboxes();

		// Returns the interleaved sample count for the given window in ms at the current channel count and sample rate.
		int32 ComputeWindowSizeSamples(const double InWindowMs) const;

		// Pops the latest samples from the IAudioSampleSource and rolls them into WindowBuffer.
		void ReadLatestSampleDataFromSource();

		// Builds CurrentFullView over the current window and delivers each receiver its range.
		void GenerateAndDeliverView();

		// Returns a view over InRange of CurrentFullView, in ms relative to now.
		// Hands back the whole window when InRange is empty, or when it covers more than has been captured so far.
		FAudioToolkitFixedSampledSequenceView MakeWindowView(const FAudioToolkitViewRange& InRange) const;

		// Returns a view over just the samples added to WindowBuffer this tick; empty when none arrived.
		FAudioToolkitFixedSampledSequenceView MakeNewSamplesView() const;

		// Empties the rolling window.
		void ClearWindow();

		// Pushes an empty view to the live inline receivers InRecipients names.
		void BroadcastEmptyView(const EEmptyViewRecipients InRecipients);

		// Empties the window, sends every inline receiver an empty view and clears every inbox: the stream starts over or stops.
		void ResetAllReceivers();

		// Empties the window and sends an empty view to the receivers borrowing it, before the window buffer moves; the stream goes on.
		void ResetWindowReceivers();

		TSharedRef<IAudioSampleSource> Source;

		// Resizeable scratch buffer used to PopAudio from the IAudioSampleSource
		TArray<float> ScratchBuffer;

		// The most recent samples, oldest-to-newest.
		// Sized to the maximum required window of any registered receiver and reallocated when that window changes.
		// Only the first NumValidWindowSamples entries are meaningful.
		TArray<float> WindowBuffer;

		// Latest array view over WindowBuffer's valid region.
		FAudioToolkitFixedSampledSequenceView CurrentFullView;

		FTSTicker::FDelegateHandle TickerHandle;

		// Counts stops, so a delivery pass can tell a receiver stopped the provider from its SetData, even if it started it again.
		uint32 NumStops = 0;

		// Set while ResetAllReceivers runs, so a receiver that stops the provider on its empty view does not start a second reset inside it.
		bool bResettingAllReceivers = false;

		int32 NumChannels = 0;
		int32 SampleRate = 0;

		// The source's discontinuity count the buffers were built at; a change means the samples broke off.
		uint32 DiscontinuityCount = 0;

		int32 WindowSizeSamples = 0;
		int32 NumValidWindowSamples = 0;

		// Count of ScratchBuffer's whole-frame samples read from the source this tick; stream receivers are fed exactly these.
		int32 NumPoppedSamples = 0;

		// Count of WindowBuffer's newest samples that arrived this tick; deferred inboxes are fed exactly these.
		int32 NumNewWindowSamples = 0;

		bool bBuffersInitialized = false;
	};
}

#undef UE_API
