// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "DataProviders/AudioDataProviderBase.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Interfaces/AudioThreadSafeDataRangeReceiver.h"
#include "Interfaces/AudioThreadSafeDataReceiver.h"

namespace UE::Audio::WidgetToolkit::Tests
{
	using FWindowView = FAudioToolkitFixedSampledSequenceView;

	// Records every value delivered through SetData, so a test can assert on the delivery sequence.
	class FRecordingReceiver final : public TAudioThreadSafeDataReceiver<float>
	{
	public:
		virtual void SetData(const float& InData) override
		{
			Received.Add(InData);
		}

		TArray<float> Received;
	};

	// Value provider with a public delivery pass, so tests can drive it without a real audio source.
	class FTestValueProvider final : public TAudioDataValueProviderBase<float>
	{
	public:
		// Runs one delivery pass, honouring each receiver's registered mode.
		void Deliver(const float InValue)
		{
			LatestValue = InValue;

			ForEachLiveReceiver([this, InValue](IAudioDataReceiver<float>& InReceiver, const TAudioDataReceiverEntry<float>& InEntry)
			{
				DeliverToReceiver(InReceiver, InEntry, InValue);
			});
		}

		int32 GetNumReceivers() const { return Receivers.Num(); }

		// IAudioDataProviderHandle interface overrides
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataValueProvider interface overrides
		virtual const float& GetLatestData() const override { return LatestValue; }

	private:
		float LatestValue = 0.0f;
	};

	// Records the sample count of every window delivered, and can move its own view window to trigger a resize.
	class FRecordingWindowReceiver final : public TAudioThreadSafeDataRangeReceiver<FWindowView>
	{
	public:
		virtual void SetData(const FWindowView& InData) override
		{
			ReceivedSampleCounts.Add(InData.SampleData.Num());
			ReceivedWindows.Add(TArray<float>(InData.SampleData.GetData(), InData.SampleData.Num()));
		}

		// IAudioDataRangeReceiver interface overrides
		virtual FOnViewRequestChanged& OnViewRequestChanged() override { return ViewRequestChangedDelegate; }

		// The provider's domain is ms relative to now; the test double always requests a trailing window.
		FAudioToolkitViewRequest GetViewRequest() const
		{
			FAudioToolkitViewRequest ViewRequest;
			ViewRequest.ViewRange = { -DesiredWindowMs, 0.0 };
			ViewRequest.MaxViewRange = { -MaxWindowMs, 0.0 };

			return ViewRequest;
		}

		void SetDesiredWindowMs(const float InWindowMs)
		{
			DesiredWindowMs = InWindowMs;

			ViewRequestChangedDelegate.Broadcast(GetViewRequest());
		}

		TArray<int32> ReceivedSampleCounts;

		// A copy of each delivered window's samples, so a test can assert on values as well as counts.
		TArray<TArray<float>> ReceivedWindows;

		float DesiredWindowMs = 50.0f;
		float MaxWindowMs = 500.0f;

	private:
		FOnViewRequestChanged ViewRequestChangedDelegate;
	};

	// Range provider with a public delivery pass and a one-sample-per-millisecond inbox sizing rule.
	class FTestRangeProvider final : public TAudioDataRangeProviderBase<FWindowView>
	{
	public:
		FTestRangeProvider()
			: TAudioDataRangeProviderBase<FWindowView>(FAudioToolkitViewRange{ -50.0, 0.0 })
		{
		}

		void Deliver(const FWindowView& InView)
		{
			ForEachLiveReceiver([this, &InView](IAudioDataReceiver<FWindowView>& InReceiver, const TAudioDataRangeReceiverEntry<FWindowView>& InEntry)
			{
				DeliverToReceiver(InReceiver, InEntry, InView);
			});
		}

		int32 GetNumReceivers() const { return Receivers.Num(); }

		// Returns the length of the range resolved for a receiver, or -1 when it is not registered.
		float GetDeliveredWindowMsFor(const IAudioDataReceiver<FWindowView>* InReceiver)
		{
			const TAudioDataRangeReceiverEntry<FWindowView>* const Entry = FindEntry(InReceiver);

			return Entry ? static_cast<float>(Entry->DeliveredRange.Length()) : -1.0f;
		}

		// Returns the full range resolved for a receiver, or an empty range when it is not registered.
		FAudioToolkitViewRange GetDeliveredRangeFor(const IAudioDataReceiver<FWindowView>* InReceiver)
		{
			const TAudioDataRangeReceiverEntry<FWindowView>* const Entry = FindEntry(InReceiver);

			return Entry ? Entry->DeliveredRange : FAudioToolkitViewRange();
		}

		float GetAppliedRequiredWindowMs() const { return AppliedRequiredWindowMs; }

		// Queues a view request directly, so a test can order one ahead of its matching Add.
		void EnqueueViewRequestFor(const TSharedRef<IAudioDataRangeReceiver<FWindowView>>& InReceiver, const FAudioToolkitViewRequest& InViewRequest)
		{
			TAudioDataRangeReceiverEntry<FWindowView> CommandEntry;
			CommandEntry.Receiver = InReceiver;
			CommandEntry.ViewRequest = InViewRequest;

			EnqueueSetReceiverViewRequest(MoveTemp(CommandEntry));
		}

		// IAudioDataProviderHandle interface overrides
		virtual void Start() override {}
		virtual void Stop() override {}

		// IAudioDataRangeProvider interface overrides
		virtual const FWindowView& GetLatestData() const override { return LatestView; }

	protected:
		virtual void ApplyRequiredViewRange(const FAudioToolkitViewRange& InRequiredRange) override
		{
			AppliedRequiredWindowMs = static_cast<float>(InRequiredRange.Length());
		}

		// One sample per millisecond, so capacity arithmetic is obvious in the tests; the format matches MakeView's.
		virtual void SizeInbox(TAudioDataChannel<FWindowView>& InInbox, const FAudioToolkitViewRange& InRange) override
		{
			const int32 WindowSamples = FMath::Max(1, FMath::RoundToInt32(InRange.Length()));
			const int32 EndOffsetSamples = FMath::Max(0, FMath::RoundToInt32(-InRange.Max));

			InInbox.SetWindow(WindowSamples, EndOffsetSamples, 2, 48000);
		}

	private:
		FWindowView LatestView;

		float AppliedRequiredWindowMs = 0.0f;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
