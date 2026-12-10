// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AudioToolkitTestProvidersAndReceivers.h"
#include "Containers/Array.h"
#include "Misc/AutomationTest.h"
#include "Settings/AudioToolkitMeterEnvelopeSettings.h"
#include "Templates/SharedPointer.h"
#include "UMGWidgets/AudioToolkitMeterWidgetUMG.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SAudioToolkitMeterWidget.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// The Slate meter builds a text readout, whose style needs a running Slate application.
#define AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace AudioToolkitMeterWidgetUMGTestsPrivate
{
	using namespace UE::Audio::WidgetToolkit;

	// A mono window holding one constant amplitude, so its peak and RMS are both that amplitude.
	struct FConstantWindow
	{
		explicit FConstantWindow(float InAmplitude)
		{
			Samples.Init(InAmplitude, 64);
		}

		FAudioToolkitFixedSampledSequenceView GetView() const
		{
			return FAudioToolkitFixedSampledSequenceView{
				.SampleData    = Samples,
				.NumDimensions = 1,
				.SampleRate    = 48000 };
		}

		TArray<float> Samples;
	};

	// A UMG meter with attack 0, so every delivered level shows at once, and the given release time.
	TStrongObjectPtr<UAudioToolkitMeterWidget> MakeMeter(float InReleaseTimeMs)
	{
		TStrongObjectPtr<UAudioToolkitMeterWidget> Meter(NewObject<UAudioToolkitMeterWidget>(GetTransientPackage()));
		Meter->EnvelopeSettings.AttackTimeMs = 0.0f;
		Meter->EnvelopeSettings.ReleaseTimeMs = InReleaseTimeMs;

		return Meter;
	}

	// The UMG meter's own widget is the Slate meter, unwrapped, so the cast is safe.
	TSharedRef<SAudioToolkitMeterWidget> TakeSlateMeter(UAudioToolkitMeterWidget& InMeter)
	{
		return StaticCastSharedRef<SAudioToolkitMeterWidget>(InMeter.TakeWidget());
	}

	// Where a Slate meter with the UMG meter's settings puts the bar for a level.
	float GetExpectedBarPosition(const UAudioToolkitMeterWidget& InMeter, float InLevel)
	{
		const TSharedRef<SAudioToolkitMeterWidget> Reference = SNew(SAudioToolkitMeterWidget)
			.Settings(InMeter.Settings);
		Reference->SetData(InLevel);

		return Reference->GetValueProvider()->GetLatestData();
	}

	// Attaches the provider and runs the pass that applies the queued registration, before any test window.
	void AttachAndRegister(UAudioToolkitMeterWidget& InMeter, const TSharedRef<Tests::FTestRangeProvider>& InProvider)
	{
		InMeter.AttachToProvider(InProvider);
		InProvider->Deliver(FAudioToolkitFixedSampledSequenceView());
	}
}

// Slate can release and rebuild the meter's widget at any time; the envelope provider stays attached and feeds the new one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGRebuildKeepsEnvelopeTest, "AudioWidgetToolkit.MeterWidgetUMG.RebuildKeepsEnvelope", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGRebuildKeepsEnvelopeTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(0.0f);
	const TSharedRef<Tests::FTestRangeProvider> Provider = MakeShared<Tests::FTestRangeProvider>();
	const FConstantWindow LoudWindow(0.8f);
	const FConstantWindow QuietWindow(0.1f);

	TSharedPtr<SAudioToolkitMeterWidget> FirstSlateMeter = TakeSlateMeter(*Meter);
	AttachAndRegister(*Meter, Provider);
	Provider->Deliver(LoudWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The first Slate meter shows the delivered level", FirstSlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.8f), UE_KINDA_SMALL_NUMBER);

	// Slate drops its widget first, then the UMG meter releases its resources, as on a real rebuild.
	const TWeakPtr<SAudioToolkitMeterWidget> WeakFirstSlateMeter = FirstSlateMeter;
	FirstSlateMeter.Reset();
	Meter->ReleaseSlateResources(true);

	UTEST_FALSE("Nothing keeps the released Slate meter alive", WeakFirstSlateMeter.IsValid());

	const TSharedRef<SAudioToolkitMeterWidget> SecondSlateMeter = TakeSlateMeter(*Meter);
	Provider->Deliver(QuietWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The rebuilt Slate meter shows the next delivered level", SecondSlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.1f), UE_KINDA_SMALL_NUMBER);

	return true;
}

// Detaching resets the envelope, so the next provider starts from silence, not from the last one's level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGDetachResetsEnvelopeTest, "AudioWidgetToolkit.MeterWidgetUMG.DetachResetsEnvelope", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGDetachResetsEnvelopeTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	// A release of a minute: without the reset, the level would still sit near the loud one when the quiet window arrives.
	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(60000.0f);
	const TSharedRef<Tests::FTestRangeProvider> FirstProvider = MakeShared<Tests::FTestRangeProvider>();
	const TSharedRef<Tests::FTestRangeProvider> SecondProvider = MakeShared<Tests::FTestRangeProvider>();
	const FConstantWindow LoudWindow(0.8f);
	const FConstantWindow QuietWindow(0.1f);

	const TSharedRef<SAudioToolkitMeterWidget> SlateMeter = TakeSlateMeter(*Meter);
	AttachAndRegister(*Meter, FirstProvider);
	FirstProvider->Deliver(LoudWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The first provider's level shows", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.8f), UE_KINDA_SMALL_NUMBER);

	Meter->DetachProvider();
	AttachAndRegister(*Meter, SecondProvider);
	SecondProvider->Deliver(QuietWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The second provider's level shows on its own", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.1f), UE_KINDA_SMALL_NUMBER);

	return true;
}

// A detached provider may be shared and keep running; its next pass must not silence the manual level shown after detach.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGDetachKeepsManualLevelsTest, "AudioWidgetToolkit.MeterWidgetUMG.DetachKeepsManualLevels", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGDetachKeepsManualLevelsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(0.0f);
	Meter->Channels[0].Value = 0.5f;
	const TSharedRef<Tests::FTestRangeProvider> Provider = MakeShared<Tests::FTestRangeProvider>();
	const FConstantWindow LoudWindow(0.8f);

	const TSharedRef<SAudioToolkitMeterWidget> SlateMeter = TakeSlateMeter(*Meter);
	AttachAndRegister(*Meter, Provider);
	Provider->Deliver(LoudWindow.GetView());
	Meter->DetachProvider();

	// This pass applies the queued removal, which sends the detached envelope an empty window.
	Provider->Deliver(LoudWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The manual level shows after detach", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.5f), UE_KINDA_SMALL_NUMBER);

	return true;
}

// While a data provider drives the meter, new channels change the bars and names but keep the provider's levels.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGSetChannelsKeepsProviderLevelsTest, "AudioWidgetToolkit.MeterWidgetUMG.SetChannelsKeepsProviderLevels", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGSetChannelsKeepsProviderLevelsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(0.0f);
	const TSharedRef<Tests::FTestRangeProvider> Provider = MakeShared<Tests::FTestRangeProvider>();
	const FConstantWindow LoudWindow(0.8f);

	const TSharedRef<SAudioToolkitMeterWidget> SlateMeter = TakeSlateMeter(*Meter);
	AttachAndRegister(*Meter, Provider);
	Provider->Deliver(LoudWindow.GetView());

	TArray<FAudioToolkitMeterChannel> RenamedChannels = Meter->Channels;
	RenamedChannels[0].Name = INVTEXT("Main");
	RenamedChannels[0].Value = 0.2f;
	Meter->SetChannels(RenamedChannels);

	UTEST_EQUAL_TOLERANCE("The provider's level still shows", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.8f), UE_KINDA_SMALL_NUMBER);
	UTEST_EQUAL_TOLERANCE("The manual level is stored", Meter->Channels[0].Value, 0.2f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Going from one channel to two switches the envelope to per channel; the bars start from silence, not the combined level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGChannelModeSwitchSilencesTest, "AudioWidgetToolkit.MeterWidgetUMG.ChannelModeSwitchSilences", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGChannelModeSwitchSilencesTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(0.0f);
	const TSharedRef<Tests::FTestRangeProvider> Provider = MakeShared<Tests::FTestRangeProvider>();
	const FConstantWindow LoudWindow(0.8f);

	const TSharedRef<SAudioToolkitMeterWidget> SlateMeter = TakeSlateMeter(*Meter);
	AttachAndRegister(*Meter, Provider);
	Provider->Deliver(LoudWindow.GetView());

	UTEST_EQUAL_TOLERANCE("The combined level shows", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.8f), UE_KINDA_SMALL_NUMBER);

	TArray<FAudioToolkitMeterChannel> StereoChannels = Meter->Channels;
	StereoChannels.Add(FAudioToolkitMeterChannel());
	Meter->SetChannels(StereoChannels);

	UTEST_EQUAL_TOLERANCE("The first bar starts from silence", SlateMeter->GetValueProvider()->GetLatestData(), GetExpectedBarPosition(*Meter, 0.0f), UE_KINDA_SMALL_NUMBER);

	return true;
}

// A level that is not finite is stored as the 0 the Slate meter shows for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterWidgetUMGNonFiniteLevelsTest, "AudioWidgetToolkit.MeterWidgetUMG.NonFiniteLevelsStoreZero", AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS)
bool FAudioToolkitMeterWidgetUMGNonFiniteLevelsTest::RunTest(const FString& InParameters)
{
	using namespace AudioToolkitMeterWidgetUMGTestsPrivate;

	const TStrongObjectPtr<UAudioToolkitMeterWidget> Meter = MakeMeter(0.0f);
	const float NotANumber = std::numeric_limits<float>::quiet_NaN();

	Meter->SetValues({ NotANumber });
	Meter->SetPeakValues({ std::numeric_limits<float>::infinity() });
	Meter->SetClippingValue(NotANumber);

	UTEST_EQUAL("A NaN level is stored as 0", Meter->Channels[0].Value, 0.0f);
	UTEST_EQUAL("An infinite peak is stored as 0", Meter->Channels[0].PeakValue, 0.0f);
	UTEST_EQUAL("A NaN clipping level is stored as 0", Meter->ClippingValue, 0.0f);

	TArray<FAudioToolkitMeterChannel> Channels = Meter->Channels;
	Channels[0].Value = NotANumber;
	Meter->SetChannels(Channels);

	UTEST_EQUAL("A NaN channel level is stored as 0", Meter->Channels[0].Value, 0.0f);

	return true;
}

#undef AUDIO_TOOLKIT_METER_WIDGET_UMG_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
