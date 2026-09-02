// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioToolkitTestProvidersAndReceivers.h"
#include "AudioToolkitTestUtils.h"
#include "Containers/Ticker.h"
#include "DataProviders/AudioToolkitSamplesDataProvider.h"
#include "Interfaces/IAudioSampleSource.h"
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

		// Hands the provider exactly the samples a test queued since the last tick.
		class FScriptedSampleSource final : public IAudioSampleSource
		{
		public:
			virtual int32 PopAudio(TArray<float>& OutSamples) override
			{
				OutSamples = Pending;
				Pending.Reset();

				return OutSamples.Num();
			}

			virtual int32 GetNumChannels() const override { return NumChannels; }
			virtual int32 GetSampleRate() const override { return SampleRate; }

			// Interleaved samples delivered whole on the next PopAudio.
			TArray<float> Pending;
		};

		// The provider ticks on the core ticker and tests run between engine ticks, so each pass is pumped manually.
		// Safe here because automation tests execute from the engine loop, never from inside a core ticker delegate.
		void PumpProviderTick()
		{
			FTSTicker::GetCoreTicker().Tick(0.001f);
		}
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

		const TSharedRef<FScriptedSampleSource> Source = MakeShared<FScriptedSampleSource>();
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
		Source->Pending = FirstCapture;
		PumpProviderTick();

		UTEST_EQUAL("The first pass delivered one window inline", InlineReceiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("The inline window is the full first capture", InlineReceiver->ReceivedWindows[0] == FirstCapture);

		DeferredReceiver->ReadLatestFromInbox();

		UTEST_EQUAL("The deferred read applied one window", DeferredReceiver->ReceivedWindows.Num(), 1);
		UTEST_TRUE("The deferred window is the full first capture", DeferredReceiver->ReceivedWindows[0] == FirstCapture);

		// Queue the growth; it drains inside the next pass, after that pass has pointed the full view at the old buffer.
		InlineReceiver->MaxWindowMs = GrownWindowMs;
		InlineReceiver->SetDesiredWindowMs(GrownWindowMs);

		Source->Pending = MakeRamp(40, 100.0f);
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
		Source->Pending = PostResizeCapture;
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
}

#endif // WITH_DEV_AUTOMATION_TESTS
