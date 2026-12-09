// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioToolkitTestProvidersAndReceivers.h"
#include "AudioToolkitTestUtils.h"
#include "DataProviders/AudioToolkitSamplesDataProvider.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Audio::WidgetToolkit::Tests
{
	namespace SamplesDataProviderTestsPrivate
	{
		// 2 channels at 1000 Hz: one frame per millisecond keeps the ms <-> sample math obvious.
		constexpr int32 NumChannels = 2;
		constexpr int32 SampleRate = 1000;

		constexpr float BaselineWindowMs = 50.0f;
		constexpr float GrownWindowMs = 200.0f;
		constexpr int32 BaselineWindowSamples = static_cast<int32>(BaselineWindowMs) * NumChannels;
	}

	// Regression test for the resize-mid-pass hazard: GenerateAndDeliverView points the full view at the window
	// buffer, then the drain applies a queued window growth that reallocates that buffer. The pass applying the
	// growth must deliver only revoked (empty) views, and the next pass must deliver fresh samples from the new buffer.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderResizeDuringDeliveryRevokesViews,
		"System.AudioWidgetToolkit.SamplesProvider.ResizeDuringDeliveryRevokesViews",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderResizeDuringDeliveryRevokesViews::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		// Both modes ride the same pass: the inline receiver borrows provider memory, the deferred one copies into its inbox.
		// Both start at the baseline envelope so registration alone does not resize the window.
		const TSharedRef<FRecordingWindowReceiver> InlineReceiver = MakeShared<FRecordingWindowReceiver>();
		InlineReceiver->DesiredWindowMs = BaselineWindowMs;
		InlineReceiver->MaxWindowMs = BaselineWindowMs;

		const TSharedRef<FRecordingWindowReceiver> DeferredReceiver = MakeShared<FRecordingWindowReceiver>();
		DeferredReceiver->DesiredWindowMs = BaselineWindowMs;
		DeferredReceiver->MaxWindowMs = BaselineWindowMs;

		Provider->AddRangeReceiver(InlineReceiver, InlineReceiver->GetViewRequest());
		Provider->AddCrossThreadRangeReceiver(DeferredReceiver, DeferredReceiver->GetViewRequest());

		Provider->Start();

		// First pass: registrations drain at the baseline window and a full capture is delivered undisturbed.
		const TArray<float> FirstCapture = MakeRamp(BaselineWindowSamples);
		Source->QueueChunk(FirstCapture);
		PumpProviderTick();

		UTEST_EQUAL("The first pass delivered one window inline", InlineReceiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("The inline window is the full first capture", InlineReceiver->ReceivedWindows[0] == FirstCapture);

		DeferredReceiver->ReadLatestFromInbox();

		UTEST_EQUAL("The deferred read applied one window", DeferredReceiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("The deferred window is the full first capture", DeferredReceiver->ReceivedWindows[0] == FirstCapture);

		// Queue the growth; it drains inside the next pass, after that pass has pointed the full view at the old buffer.
		InlineReceiver->MaxWindowMs = GrownWindowMs;
		InlineReceiver->SetDesiredWindowMs(GrownWindowMs);

		Source->QueueChunk(MakeRamp(40, 100.0f));
		const int32 NumInlineBeforeResize = InlineReceiver->ReceivedWindows.Num();
		PumpProviderTick();

		// The hazard pass: the window buffer was reallocated after the full view was set over it.
		// Every delivery must be a revoked empty view, never the pre-reallocation window.
		UTEST_TRUE("The resize pass revoked the inline borrow", InlineReceiver->ReceivedWindows.Num() > NumInlineBeforeResize);

		for (int32 Index = NumInlineBeforeResize; Index < InlineReceiver->ReceivedWindows.Num(); ++Index)
		{
			UTEST_EQUAL("Every inline delivery on the resize pass is empty", InlineReceiver->ReceivedWindows[Index].Num(), 0);
		}

		DeferredReceiver->ReadLatestFromInbox();

		UTEST_EQUAL("Nothing was stored for the deferred receiver on the resize pass", DeferredReceiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("The provider dropped its own borrowed view", Provider->GetLatestData().SampleData.IsEmpty());

		// Next pass: capture and delivery resume from the rebuilt buffer, so the values must match the new push exactly.
		const TArray<float> PostResizeCapture = MakeRamp(120, 200.0f);
		Source->QueueChunk(PostResizeCapture);
		const int32 NumInlineBeforeResume = InlineReceiver->ReceivedWindows.Num();
		PumpProviderTick();

		UTEST_EQUAL("Delivery resumed with one inline window", InlineReceiver->ReceivedWindows.Num(), NumInlineBeforeResume + 1);
		UTEST_TRUE("The resumed inline window is exactly the post-resize capture", InlineReceiver->ReceivedWindows.Last() == PostResizeCapture);

		DeferredReceiver->ReadLatestFromInbox();

		UTEST_EQUAL("The deferred read applied the post-resize window", DeferredReceiver->ReceivedWindows.Num(), 2);

		// The deferred inbox kept its baseline-sized window, so the read keeps the newest samples that fit it.
		const TArray<float> ExpectedDeferredWindow(PostResizeCapture.GetData() + PostResizeCapture.Num() - BaselineWindowSamples, BaselineWindowSamples);
		UTEST_TRUE("The deferred window is the newest inbox-sized slice of the post-resize capture", DeferredReceiver->ReceivedWindows.Last() == ExpectedDeferredWindow);

		return true;
	}

	// Chunks from one frame to more than twice the window, with a window resize mid-stream asked for by another receiver:
	// the stream receiver must get every sample once and in order, and the resize must not reach it as a reset.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamArriveOnceInOrder,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.ArriveOnceInOrder",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamArriveOnceInOrder::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> StreamReceiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddStreamReceiver(StreamReceiver);

		const TSharedRef<FRecordingWindowReceiver> WindowReceiver = MakeShared<FRecordingWindowReceiver>();
		WindowReceiver->DesiredWindowMs = BaselineWindowMs;
		WindowReceiver->MaxWindowMs = BaselineWindowMs;
		Provider->AddRangeReceiver(WindowReceiver, WindowReceiver->GetViewRequest());

		Provider->Start();

		const TArray<float> Signal = MakeRamp(1200);
		const TArray<int32> ChunkSizesFrames = { 1, 7, 64, 3, 120, 50, 13 };
		Source->QueueInChunks(Signal, ChunkSizesFrames);

		const int32 NumChunks = Source->GetNumQueuedChunks();

		for (int32 Pass = 0; Pass < NumChunks; ++Pass)
		{
			if (Pass == NumChunks / 2)
			{
				WindowReceiver->MaxWindowMs = GrownWindowMs;
				WindowReceiver->SetDesiredWindowMs(GrownWindowMs);
			}

			PumpProviderTick();
		}

		UTEST_TRUE("The window receiver saw the resize revoke its view", WindowReceiver->ReceivedSampleCounts.Contains(0));
		UTEST_EQUAL("Each chunk arrived in its own delivery", StreamReceiver->Deliveries.Num(), NumChunks);
		UTEST_EQUAL("The window resize did not reach the stream receiver as a reset", StreamReceiver->CountEmptyDeliveries(), 0);
		UTEST_TRUE("The deliveries joined are the signal, each sample once and in order", StreamReceiver->JoinSamples() == Signal);

		return true;
	}

	// A change of channel count, then of sample rate, each reaches a stream receiver as one empty view before the
	// samples in the new format. Stopping the provider ends the stream the same way.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamFormatChangeIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.FormatChangeIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamFormatChangeIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> StereoChunk = MakeRamp(40);
		Source->QueueChunk(StereoChunk);
		PumpProviderTick();

		const TArray<float> MonoChunk = MakeRamp(30, 100.0f);
		Source->SetFormat(1, SampleRate);
		Source->QueueChunk(MonoChunk);
		PumpProviderTick();

		const TArray<float> MonoFastChunk = MakeRamp(50, 200.0f);
		Source->SetFormat(1, SampleRate * 2);
		Source->QueueChunk(MonoFastChunk);
		PumpProviderTick();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("Three chunks and two resets were delivered", Deliveries.Num(), 5);

		UTEST_TRUE("The first delivery is the stereo chunk", Deliveries[0].Samples == StereoChunk);
		UTEST_EQUAL("The first delivery is stereo", Deliveries[0].NumDimensions, static_cast<uint32>(NumChannels));

		UTEST_TRUE("The channel count change arrived as an empty view", Deliveries[1].Samples.IsEmpty());

		UTEST_TRUE("The third delivery is the mono chunk", Deliveries[2].Samples == MonoChunk);
		UTEST_EQUAL("The third delivery is mono", Deliveries[2].NumDimensions, 1u);

		UTEST_TRUE("The sample rate change arrived as an empty view", Deliveries[3].Samples.IsEmpty());

		UTEST_TRUE("The fifth delivery is the chunk at the new rate", Deliveries[4].Samples == MonoFastChunk);
		UTEST_EQUAL("The fifth delivery carries the new rate", Deliveries[4].SampleRate, static_cast<uint32>(SampleRate * 2));

		Provider->Stop();

		UTEST_EQUAL("Stopping delivered one more view", Deliveries.Num(), 6);
		UTEST_TRUE("Stopping ended the stream with an empty view", Deliveries.Last().Samples.IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamSilentTickDeliversNothing,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.SilentTickDeliversNothing",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamSilentTickDeliversNothing::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddStreamReceiver(Receiver);

		Provider->Start();

		Source->QueueChunk(MakeRamp(20));
		PumpProviderTick();
		PumpProviderTick();
		PumpProviderTick();

		UTEST_EQUAL("Only the tick that read audio delivered", Receiver->Deliveries.Num(), 1);

		return true;
	}

	// A receiver removing itself from inside its own SetData, a receiver destroyed while registered, and a provider
	// destroyed before its receiver must all be safe, and the removed receiver must see its stream end.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamRemoveAndDestroyAreSafe,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.RemoveAndDestroyAreSafe",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamRemoveAndDestroyAreSafe::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		constexpr int32 NumPasses = 4;
		static constexpr int32 RemoveOnDelivery = 2;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		// Holds the provider strongly and itself weakly: the provider holds receivers weakly, so there is no cycle.
		const TSharedRef<FRecordingSamplesReceiver> SelfRemovingReceiver = MakeShared<FRecordingSamplesReceiver>();
		SelfRemovingReceiver->OnSetData = [Provider, WeakReceiver = SelfRemovingReceiver.ToWeakPtr()]()
		{
			const TSharedPtr<FRecordingSamplesReceiver> PinnedReceiver = WeakReceiver.Pin();

			if (PinnedReceiver.IsValid() && PinnedReceiver->Deliveries.Num() == RemoveOnDelivery)
			{
				Provider->RemoveReceiver(PinnedReceiver.ToSharedRef());
			}
		};

		const TSharedRef<FRecordingSamplesReceiver> KeptReceiver = MakeShared<FRecordingSamplesReceiver>();
		TSharedPtr<FRecordingSamplesReceiver> DestroyedReceiver = MakeShared<FRecordingSamplesReceiver>();
		const TWeakPtr<FRecordingSamplesReceiver> WeakDestroyedReceiver = DestroyedReceiver;

		Provider->AddStreamReceiver(SelfRemovingReceiver);
		Provider->AddStreamReceiver(KeptReceiver);
		Provider->AddStreamReceiver(DestroyedReceiver.ToSharedRef());

		Provider->Start();

		for (int32 Pass = 0; Pass < NumPasses; ++Pass)
		{
			Source->QueueChunk(MakeRamp(10, static_cast<float>(Pass) * 10.0f));
			PumpProviderTick();

			DestroyedReceiver.Reset();
		}

		UTEST_EQUAL("The kept receiver got every pass", KeptReceiver->Deliveries.Num(), NumPasses);
		UTEST_EQUAL("The kept receiver saw no reset", KeptReceiver->CountEmptyDeliveries(), 0);
		UTEST_FALSE("The provider did not keep the destroyed receiver alive", WeakDestroyedReceiver.IsValid());

		UTEST_EQUAL("The removed receiver got its passes up to the removal, then one more view", SelfRemovingReceiver->Deliveries.Num(), RemoveOnDelivery + 1);
		UTEST_TRUE("The removal ended the removed receiver's stream with an empty view", SelfRemovingReceiver->Deliveries.Last().Samples.IsEmpty());

		// The provider goes first: its receiver sees the stream end and nothing after.
		const TSharedRef<FTestSampleSource> ShortLivedSource = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		TSharedPtr<FAudioToolkitSamplesDataProvider> ShortLivedProvider = MakeShared<FAudioToolkitSamplesDataProvider>(ShortLivedSource, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> OrphanedReceiver = MakeShared<FRecordingSamplesReceiver>();
		ShortLivedProvider->AddStreamReceiver(OrphanedReceiver);
		ShortLivedProvider->Start();

		ShortLivedSource->QueueChunk(MakeRamp(10));
		PumpProviderTick();

		ShortLivedProvider.Reset();

		const int32 NumDeliveriesAtDestruction = OrphanedReceiver->Deliveries.Num();

		UTEST_TRUE("The receiver got the audio before its provider was destroyed", NumDeliveriesAtDestruction > 1 && !OrphanedReceiver->Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("Destroying the provider ended the receiver's stream with an empty view", OrphanedReceiver->Deliveries.Last().Samples.IsEmpty());
		UTEST_EQUAL("The stream ended once", OrphanedReceiver->CountEmptyDeliveries(), 1);

		ShortLivedSource->QueueChunk(MakeRamp(10));
		PumpProviderTick();

		UTEST_EQUAL("Nothing reached the receiver after its provider was destroyed", OrphanedReceiver->Deliveries.Num(), NumDeliveriesAtDestruction);

		return true;
	}

	// A stream receiver stopping the provider from its own SetData mid-pass must be safe: every inline stream ends with one
	// empty view and nothing after it, a registration queued from that SetData waits for the next pass, and Start resumes delivery.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamStopFromSetDataIsSafe,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.StopFromSetDataIsSafe",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamStopFromSetDataIsSafe::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		static constexpr int32 StopOnDelivery = 2;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> LateReceiver = MakeShared<FRecordingSamplesReceiver>();

		// Holds the provider strongly and itself weakly: the provider holds receivers weakly, so there is no cycle.
		const TSharedRef<FRecordingSamplesReceiver> StoppingReceiver = MakeShared<FRecordingSamplesReceiver>();
		StoppingReceiver->OnSetData = [Provider, LateReceiver, WeakReceiver = StoppingReceiver.ToWeakPtr()]()
		{
			const TSharedPtr<FRecordingSamplesReceiver> PinnedReceiver = WeakReceiver.Pin();

			if (PinnedReceiver.IsValid() && PinnedReceiver->Deliveries.Num() == StopOnDelivery)
			{
				Provider->AddStreamReceiver(LateReceiver);
				Provider->Stop();
			}
		};

		const TSharedRef<FRecordingSamplesReceiver> FirstReceiver = MakeShared<FRecordingSamplesReceiver>();
		const TSharedRef<FRecordingSamplesReceiver> LastReceiver = MakeShared<FRecordingSamplesReceiver>();

		// Registered on both sides of the stopping receiver, so one of them is visited after the stop whatever the pass order.
		Provider->AddStreamReceiver(FirstReceiver);
		Provider->AddStreamReceiver(StoppingReceiver);
		Provider->AddStreamReceiver(LastReceiver);

		Provider->Start();

		for (int32 Pass = 0; Pass < StopOnDelivery; ++Pass)
		{
			Source->QueueChunk(MakeRamp(10, static_cast<float>(Pass) * 10.0f));
			PumpProviderTick();
		}

		for (const TSharedRef<FRecordingSamplesReceiver>& Receiver : { FirstReceiver, StoppingReceiver, LastReceiver })
		{
			UTEST_EQUAL("Each stream ended once", Receiver->CountEmptyDeliveries(), 1);
			UTEST_TRUE("Each stream ended with an empty view and got nothing after it", Receiver->Deliveries.Last().Samples.IsEmpty());
		}

		UTEST_EQUAL("The stopping receiver got its passes, then the empty view", StoppingReceiver->Deliveries.Num(), StopOnDelivery + 1);
		UTEST_EQUAL("The registration queued from SetData waits for the next pass", LateReceiver->Deliveries.Num(), 0);

		const TArray<float> ChunkAfterStop = MakeRamp(10, 100.0f);
		Source->QueueChunk(ChunkAfterStop);

		const int32 NumFirstDeliveriesAtStop = FirstReceiver->Deliveries.Num();
		PumpProviderTick();

		UTEST_EQUAL("Nothing is delivered while stopped", FirstReceiver->Deliveries.Num(), NumFirstDeliveriesAtStop);

		Provider->Start();
		PumpProviderTick();

		UTEST_TRUE("Start resumes delivery", FirstReceiver->Deliveries.Last().Samples == ChunkAfterStop);
		UTEST_EQUAL("The queued registration was applied by the restart's first pass", LateReceiver->Deliveries.Num(), 1);
		UTEST_TRUE("Its first delivery is the chunk", LateReceiver->Deliveries[0].Samples == ChunkAfterStop);

		return true;
	}

	// A receiver that stops the provider on every empty view, as one treating any reset as "stop everything" would, must not recurse:
	// a stop from inside a restart's or a stop's reset leaves that reset to reach every receiver, so each stream ends with one empty view.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamStopOnEmptyViewIsSafe,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.StopOnEmptyViewIsSafe",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamStopOnEmptyViewIsSafe::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		// Holds the provider strongly and itself weakly: the provider holds receivers weakly, so there is no cycle.
		const TSharedRef<FRecordingSamplesReceiver> StoppingReceiver = MakeShared<FRecordingSamplesReceiver>();
		StoppingReceiver->OnSetData = [Provider, WeakReceiver = StoppingReceiver.ToWeakPtr()]()
		{
			const TSharedPtr<FRecordingSamplesReceiver> PinnedReceiver = WeakReceiver.Pin();

			if (PinnedReceiver.IsValid() && PinnedReceiver->Deliveries.Last().Samples.IsEmpty())
			{
				Provider->Stop();
			}
		};

		const TSharedRef<FRecordingSamplesReceiver> FirstReceiver = MakeShared<FRecordingSamplesReceiver>();
		const TSharedRef<FRecordingSamplesReceiver> LastReceiver = MakeShared<FRecordingSamplesReceiver>();

		// Registered on both sides of the stopping receiver, so one of them is visited after the stop whatever the pass order.
		Provider->AddStreamReceiver(FirstReceiver);
		Provider->AddStreamReceiver(StoppingReceiver);
		Provider->AddStreamReceiver(LastReceiver);

		Provider->Start();

		Source->QueueChunk(MakeRamp(10));
		PumpProviderTick();

		// The restart's reset reaches the stopping receiver, which stops the provider from inside that reset.
		const TArray<float> RestartedChunk = MakeRamp(10, 100.0f);
		Source->RestartCapture();
		Source->QueueChunk(RestartedChunk);
		PumpProviderTick();

		for (const TSharedRef<FRecordingSamplesReceiver>& Receiver : { FirstReceiver, StoppingReceiver, LastReceiver })
		{
			UTEST_EQUAL("The restart ended each stream once", Receiver->CountEmptyDeliveries(), 1);
			UTEST_TRUE("Each stream ended with an empty view and got nothing after it", Receiver->Deliveries.Last().Samples.IsEmpty());
		}

		Provider->Start();
		PumpProviderTick();

		UTEST_TRUE("Start resumes with the restarted audio", FirstReceiver->Deliveries.Last().Samples == RestartedChunk);

		// A stop from outside reaches the stopping receiver too, which stops the provider again from inside the stop's reset.
		Provider->Stop();

		for (const TSharedRef<FRecordingSamplesReceiver>& Receiver : { FirstReceiver, StoppingReceiver, LastReceiver })
		{
			UTEST_EQUAL("The stop ended each stream once more", Receiver->CountEmptyDeliveries(), 2);
			UTEST_TRUE("Each stream ended with an empty view", Receiver->Deliveries.Last().Samples.IsEmpty());
		}

		return true;
	}

	// A range receiver holding the window up expires, and the view revoke its pruning sends reaches a receiver that queues a
	// registration and stops the provider: the stop's own pass must neither drain nor prune under the revoke's loop.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStopWhilePruningIsSafe,
		"System.AudioWidgetToolkit.SamplesProvider.StopWhilePruningIsSafe",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStopWhilePruningIsSafe::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		// Its maximum view is longer than the baseline window, so pruning it shrinks the window and revokes the inline views.
		TSharedPtr<FRecordingWindowReceiver> WindowHoldingReceiver = MakeShared<FRecordingWindowReceiver>();
		Provider->AddRangeReceiver(WindowHoldingReceiver.ToSharedRef(), WindowHoldingReceiver->GetViewRequest());

		const TSharedRef<FRecordingSamplesReceiver> LateReceiver = MakeShared<FRecordingSamplesReceiver>();

		bool bStopOnEmptyView = false;

		// Holds the provider strongly and itself weakly: the provider holds receivers weakly, so there is no cycle.
		const TSharedRef<FRecordingSamplesReceiver> StoppingReceiver = MakeShared<FRecordingSamplesReceiver>();
		StoppingReceiver->OnSetData = [Provider, LateReceiver, &bStopOnEmptyView, WeakReceiver = StoppingReceiver.ToWeakPtr()]()
		{
			const TSharedPtr<FRecordingSamplesReceiver> PinnedReceiver = WeakReceiver.Pin();

			if (bStopOnEmptyView && PinnedReceiver.IsValid() && PinnedReceiver->Deliveries.Last().Samples.IsEmpty())
			{
				bStopOnEmptyView = false;

				Provider->AddStreamReceiver(LateReceiver);
				Provider->Stop();
			}
		};

		Provider->AddReceiver(StoppingReceiver);

		Provider->Start();

		Source->QueueChunk(MakeRamp(20));
		PumpProviderTick();

		WindowHoldingReceiver.Reset();
		bStopOnEmptyView = true;

		Source->QueueChunk(MakeRamp(20, 100.0f));
		PumpProviderTick();

		UTEST_FALSE("The revoke reached the stopping receiver, which stopped the provider", bStopOnEmptyView);
		UTEST_TRUE("The stopping receiver's last view is empty", StoppingReceiver->Deliveries.Last().Samples.IsEmpty());
		UTEST_EQUAL("The registration queued from the revoke waits for the next pass", LateReceiver->Deliveries.Num(), 0);

		const TArray<float> ChunkAfterRestart = MakeRamp(10, 200.0f);
		Source->QueueChunk(ChunkAfterRestart);

		Provider->Start();
		PumpProviderTick();

		UTEST_EQUAL("The queued registration was applied by the restart's first pass", LateReceiver->Deliveries.Num(), 1);
		UTEST_TRUE("Its first delivery is the chunk", LateReceiver->Deliveries[0].Samples == ChunkAfterRestart);

		return true;
	}

	// The cross-thread form of ArriveOnceInOrder, reading only every other pass so reads coalesce several passes:
	// after the reset that opens the stream, every sample arrives once and in order, and the window resize is not a reset.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadArriveOnceInOrder,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadArriveOnceInOrder",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadArriveOnceInOrder::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> StreamReceiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(StreamReceiver);

		const TSharedRef<FRecordingWindowReceiver> WindowReceiver = MakeShared<FRecordingWindowReceiver>();
		WindowReceiver->DesiredWindowMs = BaselineWindowMs;
		WindowReceiver->MaxWindowMs = BaselineWindowMs;
		Provider->AddRangeReceiver(WindowReceiver, WindowReceiver->GetViewRequest());

		Provider->Start();

		const TArray<float> Signal = MakeRamp(1200);
		const TArray<int32> ChunkSizesFrames = { 1, 7, 64, 3, 120, 50, 13 };
		Source->QueueInChunks(Signal, ChunkSizesFrames);

		const int32 NumChunks = Source->GetNumQueuedChunks();

		for (int32 Pass = 0; Pass < NumChunks; ++Pass)
		{
			if (Pass == NumChunks / 2)
			{
				WindowReceiver->MaxWindowMs = GrownWindowMs;
				WindowReceiver->SetDesiredWindowMs(GrownWindowMs);
			}

			PumpProviderTick();

			if (Pass % 2 == 1)
			{
				StreamReceiver->ReadInboxUntilEmpty();
			}
		}

		StreamReceiver->ReadInboxUntilEmpty();

		UTEST_TRUE("The window receiver saw the resize revoke its view", WindowReceiver->ReceivedSampleCounts.Contains(0));
		UTEST_TRUE("The stream opened with a reset", !StreamReceiver->Deliveries.IsEmpty() && StreamReceiver->Deliveries[0].Samples.IsEmpty());
		UTEST_EQUAL("The window resize did not reach the stream receiver as a reset", StreamReceiver->CountEmptyDeliveries(), 1);
		UTEST_TRUE("The deliveries joined are the signal, each sample once and in order", StreamReceiver->JoinSamples() == Signal);

		return true;
	}

	// A reader that falls further behind than its inbox holds gets a reset, never a gap: the queued backlog is dropped
	// with the store that overflowed, and the stream resumes from the next store.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadSlowReaderIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadSlowReaderIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadSlowReaderIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		// The inbox holds one second, 2000 samples here, so two of these do not fit at once.
		constexpr int32 ChunkNumSamples = 1600;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> FirstChunk = MakeRamp(ChunkNumSamples);
		Source->QueueChunk(FirstChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		// Unread: the first fits, the second overflows.
		Source->QueueChunk(MakeRamp(ChunkNumSamples, 10000.0f));
		PumpProviderTick();
		Source->QueueChunk(MakeRamp(ChunkNumSamples, 20000.0f));
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<float> ResumeChunk = MakeRamp(ChunkNumSamples, 30000.0f);
		Source->QueueChunk(ResumeChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("Two resets and two chunks were delivered", Deliveries.Num(), 4);
		UTEST_TRUE("The stream opened with a reset", Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The first chunk arrived whole", Deliveries[1].Samples == FirstChunk);
		UTEST_TRUE("The overflow arrived as a reset", Deliveries[2].Samples.IsEmpty());
		UTEST_TRUE("The stream resumed with the next chunk, whole", Deliveries[3].Samples == ResumeChunk);

		return true;
	}

	// A change of channel count reaches a cross-thread stream receiver as one empty view before the samples in the new
	// format, and stopping the provider ends the stream the same way.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadFormatChangeIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadFormatChangeIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadFormatChangeIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> StereoChunk = MakeRamp(40);
		Source->QueueChunk(StereoChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<float> MonoChunk = MakeRamp(30, 100.0f);
		Source->SetFormat(1, SampleRate);
		Source->QueueChunk(MonoChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		Provider->Stop();
		Receiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("Two chunks and three resets were delivered", Deliveries.Num(), 5);
		UTEST_TRUE("The stream opened with a reset", Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The second delivery is the stereo chunk", Deliveries[1].Samples == StereoChunk);
		UTEST_EQUAL("The second delivery is stereo", Deliveries[1].NumDimensions, static_cast<uint32>(NumChannels));
		UTEST_TRUE("The channel count change arrived as an empty view", Deliveries[2].Samples.IsEmpty());
		UTEST_TRUE("The fourth delivery is the mono chunk", Deliveries[3].Samples == MonoChunk);
		UTEST_EQUAL("The fourth delivery is mono", Deliveries[3].NumDimensions, 1u);
		UTEST_TRUE("Stopping ended the stream with an empty view", Deliveries[4].Samples.IsEmpty());

		return true;
	}

	// Removing a cross-thread stream receiver ends its stream, so a later re-add resumes after a reset and never
	// delivers the samples left in the inbox from before the removal.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadRemoveAndReAddIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadRemoveAndReAddIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadRemoveAndReAddIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> FirstChunk = MakeRamp(20);
		Source->QueueChunk(FirstChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		// Stored but never read before the removal.
		Source->QueueChunk(MakeRamp(20, 100.0f));
		PumpProviderTick();

		// The removal applies at the top of this pass, so this chunk reaches no one.
		Provider->RemoveReceiver(Receiver);
		Source->QueueChunk(MakeRamp(20, 200.0f));
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		Provider->AddCrossThreadStreamReceiver(Receiver);
		const TArray<float> ReAddedChunk = MakeRamp(20, 300.0f);
		Source->QueueChunk(ReAddedChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("Two resets and two chunks were delivered", Deliveries.Num(), 4);
		UTEST_TRUE("The stream opened with a reset", Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The first chunk arrived", Deliveries[1].Samples == FirstChunk);
		UTEST_TRUE("The removal ended the stream with an empty view", Deliveries[2].Samples.IsEmpty());
		UTEST_TRUE("After the re-add only the new chunk arrived", Deliveries[3].Samples == ReAddedChunk);

		return true;
	}

	// A source that restarts capture in the same format reaches inline and cross-thread stream receivers as a reset
	// between the audio from before and after the restart.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCaptureRestartIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CaptureRestartIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCaptureRestartIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> InlineReceiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddStreamReceiver(InlineReceiver);

		const TSharedRef<FRecordingSamplesReceiver> CrossThreadReceiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(CrossThreadReceiver);

		Provider->Start();

		const TArray<float> BeforeRestartChunk = MakeRamp(20);
		Source->QueueChunk(BeforeRestartChunk);
		PumpProviderTick();
		CrossThreadReceiver->ReadInboxUntilEmpty();

		const TArray<float> AfterRestartChunk = MakeRamp(20, 100.0f);
		Source->RestartCapture();
		Source->QueueChunk(AfterRestartChunk);
		PumpProviderTick();
		CrossThreadReceiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& InlineDeliveries = InlineReceiver->Deliveries;

		UTEST_EQUAL("The inline receiver got two chunks and a reset", InlineDeliveries.Num(), 3);
		UTEST_TRUE("The inline receiver got the chunk from before the restart", InlineDeliveries[0].Samples == BeforeRestartChunk);
		UTEST_TRUE("The restart reached the inline receiver as an empty view", InlineDeliveries[1].Samples.IsEmpty());
		UTEST_TRUE("The inline receiver got the chunk from after the restart", InlineDeliveries[2].Samples == AfterRestartChunk);

		const TArray<FRecordingSamplesReceiver::FDelivery>& CrossThreadDeliveries = CrossThreadReceiver->Deliveries;

		UTEST_EQUAL("The cross-thread receiver got two chunks and two resets", CrossThreadDeliveries.Num(), 4);
		UTEST_TRUE("The stream opened with a reset", CrossThreadDeliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The cross-thread receiver got the chunk from before the restart", CrossThreadDeliveries[1].Samples == BeforeRestartChunk);
		UTEST_TRUE("The restart reached the cross-thread receiver as an empty view", CrossThreadDeliveries[2].Samples.IsEmpty());
		UTEST_TRUE("The cross-thread receiver got the chunk from after the restart", CrossThreadDeliveries[3].Samples == AfterRestartChunk);

		return true;
	}

	// A source format that drops out and returns unchanged reaches a cross-thread stream receiver as a reset, even
	// though its inbox keeps the same size and format.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadFormatDropoutIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadFormatDropoutIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadFormatDropoutIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> BeforeDropoutChunk = MakeRamp(20);
		Source->QueueChunk(BeforeDropoutChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		Source->SetFormat(0, 0);
		PumpProviderTick();

		const TArray<float> AfterDropoutChunk = MakeRamp(20, 100.0f);
		Source->SetFormat(NumChannels, SampleRate);
		Source->QueueChunk(AfterDropoutChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("Two chunks and two resets were delivered", Deliveries.Num(), 4);
		UTEST_TRUE("The stream opened with a reset", Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The chunk from before the dropout arrived", Deliveries[1].Samples == BeforeDropoutChunk);
		UTEST_TRUE("The dropout arrived as an empty view", Deliveries[2].Samples.IsEmpty());
		UTEST_TRUE("The chunk from after the dropout arrived whole", Deliveries[3].Samples == AfterDropoutChunk);

		return true;
	}

	// One tick that reads more than the cross-thread inbox holds, with the reader caught up, reaches the receiver whole and with no reset.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderStreamCrossThreadLongTickIsNotReset,
		"System.AudioWidgetToolkit.SamplesProvider.Stream.CrossThreadLongTickIsNotReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderStreamCrossThreadLongTickIsNotReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		// The inbox holds one second, 2000 samples here.
		constexpr int32 LongChunkNumSamples = 3000;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingSamplesReceiver> Receiver = MakeShared<FRecordingSamplesReceiver>();
		Provider->AddCrossThreadStreamReceiver(Receiver);

		Provider->Start();

		const TArray<float> FirstChunk = MakeRamp(20);
		Source->QueueChunk(FirstChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<float> LongChunk = MakeRamp(LongChunkNumSamples, 100.0f);
		Source->QueueChunk(LongChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<float> NextChunk = MakeRamp(20, 10000.0f);
		Source->QueueChunk(NextChunk);
		PumpProviderTick();
		Receiver->ReadInboxUntilEmpty();

		const TArray<FRecordingSamplesReceiver::FDelivery>& Deliveries = Receiver->Deliveries;

		UTEST_EQUAL("The opening reset and three chunks were delivered", Deliveries.Num(), 4);
		UTEST_TRUE("The stream opened with a reset", Deliveries[0].Samples.IsEmpty());
		UTEST_TRUE("The first chunk arrived", Deliveries[1].Samples == FirstChunk);
		UTEST_TRUE("The long chunk arrived whole", Deliveries[2].Samples == LongChunk);
		UTEST_TRUE("The stream went on with the next chunk", Deliveries[3].Samples == NextChunk);

		return true;
	}

	// A source format that drops out and returns unchanged empties a cross-thread window receiver's window, so audio from
	// before the dropout never joins the audio after it.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderWindowCrossThreadFormatDropoutIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Window.CrossThreadFormatDropoutIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderWindowCrossThreadFormatDropoutIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingWindowReceiver> Receiver = MakeShared<FRecordingWindowReceiver>();
		Receiver->DesiredWindowMs = BaselineWindowMs;
		Receiver->MaxWindowMs = BaselineWindowMs;
		Provider->AddCrossThreadRangeReceiver(Receiver, Receiver->GetViewRequest());

		Provider->Start();

		const TArray<float> BeforeDropoutChunk = MakeRamp(40);
		Source->QueueChunk(BeforeDropoutChunk);
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		UTEST_EQUAL("The first read applied one window", Receiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("It is the chunk from before the dropout", Receiver->ReceivedWindows[0] == BeforeDropoutChunk);

		Source->SetFormat(0, 0);
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		UTEST_EQUAL("The read after the dropout applied a window", Receiver->ReceivedWindows.Num(), 2);
		UTEST_TRUE("The dropout emptied the window", Receiver->ReceivedWindows[1].IsEmpty());

		const TArray<float> AfterDropoutChunk = MakeRamp(20, 100.0f);
		Source->SetFormat(NumChannels, SampleRate);
		Source->QueueChunk(AfterDropoutChunk);
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		UTEST_EQUAL("The read after the format returned applied a window", Receiver->ReceivedWindows.Num(), 3);
		UTEST_TRUE("The window holds only the chunk from after the dropout", Receiver->ReceivedWindows[2] == AfterDropoutChunk);

		return true;
	}

	// A source that restarts capture in the same format empties a cross-thread window receiver's window, so audio from
	// before the restart never joins the audio after it.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitSamplesProviderWindowCrossThreadCaptureRestartIsReset,
		"System.AudioWidgetToolkit.SamplesProvider.Window.CrossThreadCaptureRestartIsReset",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitSamplesProviderWindowCrossThreadCaptureRestartIsReset::RunTest(const FString&)
	{
		using namespace SamplesDataProviderTestsPrivate;

		// Every chunk after the restart starts at this value or above, and the chunk before it stays below.
		const float FirstRestartedValue = 100.0f;

		const TSharedRef<FTestSampleSource> Source = MakeShared<FTestSampleSource>(NumChannels, SampleRate);
		const TSharedRef<FAudioToolkitSamplesDataProvider> Provider = MakeShared<FAudioToolkitSamplesDataProvider>(Source, BaselineWindowMs);

		const TSharedRef<FRecordingWindowReceiver> Receiver = MakeShared<FRecordingWindowReceiver>();
		Receiver->DesiredWindowMs = BaselineWindowMs;
		Receiver->MaxWindowMs = BaselineWindowMs;
		Provider->AddCrossThreadRangeReceiver(Receiver, Receiver->GetViewRequest());

		Provider->Start();

		const TArray<float> BeforeRestartChunk = MakeRamp(40);
		Source->QueueChunk(BeforeRestartChunk);
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		UTEST_TRUE("The first window is the chunk from before the restart", Receiver->ReceivedWindows.Num() == 1 && Receiver->ReceivedWindows[0] == BeforeRestartChunk);

		Source->RestartCapture();
		Source->QueueChunk(MakeRamp(20, FirstRestartedValue));
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		const TArray<float> LaterChunk = MakeRamp(20, 2.0f * FirstRestartedValue);
		Source->QueueChunk(LaterChunk);
		PumpProviderTick();
		Receiver->ReadLatestFromInbox();

		UTEST_EQUAL("Each read after the restart applied a window", Receiver->ReceivedWindows.Num(), 3);

		// The chunk stored in the restart's own tick goes with the clear, which the reader applies at its next read.
		UTEST_TRUE("The read after the restart is the reset", Receiver->ReceivedWindows[1].IsEmpty());
		UTEST_TRUE("The next window holds only the chunk after it", Receiver->ReceivedWindows[2] == LaterChunk);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
