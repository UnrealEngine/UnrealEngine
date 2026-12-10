// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Utils/AudioToolkitMeterPeakHold.h"

#if WITH_DEV_AUTOMATION_TESTS

#define AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

// Rise: a level at or above the peak is taken immediately, whatever the hold and fall times.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldRiseTest, "AudioWidgetToolkit.MeterPeakHold.Rise", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldRiseTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	FAudioToolkitMeterPeakHold PeakHold;

	TestEqual(TEXT("First level is taken"),  PeakHold.Update(0.5f, 0.05f, 1000.0f, 300.0f), 0.5f);
	TestEqual(TEXT("Louder level is taken"), PeakHold.Update(0.8f, 0.05f, 1000.0f, 300.0f), 0.8f);

	return true;
}

// Hold: a lower level keeps the peak until the hold time has elapsed, then the peak starts to fall.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldHoldTest, "AudioWidgetToolkit.MeterPeakHold.Hold", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldHoldTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr float DeltaSeconds = 0.05f;
	constexpr float HoldTimeMs   = 100.0f;
	constexpr float FallTimeMs   = 300.0f;

	FAudioToolkitMeterPeakHold PeakHold;
	PeakHold.Update(0.8f, DeltaSeconds, HoldTimeMs, FallTimeMs);

	// 100 ms of hold covers two 50 ms updates.
	TestEqual(TEXT("Held after 50 ms"),  PeakHold.Update(0.2f, DeltaSeconds, HoldTimeMs, FallTimeMs), 0.8f);
	TestEqual(TEXT("Held after 100 ms"), PeakHold.Update(0.2f, DeltaSeconds, HoldTimeMs, FallTimeMs), 0.8f);
	TestTrue(TEXT("Falls once the hold has elapsed"), PeakHold.Update(0.2f, DeltaSeconds, HoldTimeMs, FallTimeMs) < 0.8f);

	return true;
}

// Hold overshoot: when the hold ends partway through an update, the rest of that update already falls.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldHoldOvershootTest, "AudioWidgetToolkit.MeterPeakHold.HoldOvershoot", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldHoldOvershootTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr float DeltaSeconds = 0.07f;
	constexpr float HoldTimeMs   = 100.0f;
	constexpr float FallTimeMs   = 300.0f;

	FAudioToolkitMeterPeakHold PeakHold;
	PeakHold.Update(0.8f, DeltaSeconds, HoldTimeMs, FallTimeMs);

	// 70 ms leaves 30 ms of hold; the next 70 ms holds for those 30 ms and falls for the remaining 40 ms.
	const float ExpectedCoefficient = 1.0f - FMath::Exp(-0.04f / (FallTimeMs * 0.001f));
	const float ExpectedPeak = FMath::Lerp(0.8f, 0.2f, ExpectedCoefficient);

	TestEqual(TEXT("Held after 70 ms"), PeakHold.Update(0.2f, DeltaSeconds, HoldTimeMs, FallTimeMs), 0.8f);
	TestEqual(TEXT("Falls for the time past the hold"), PeakHold.Update(0.2f, DeltaSeconds, HoldTimeMs, FallTimeMs), ExpectedPeak, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Fall: after the hold, the peak eases toward the level with the fall time as a one-pole time constant.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldFallTest, "AudioWidgetToolkit.MeterPeakHold.Fall", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldFallTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr float DeltaSeconds = 0.05f;
	constexpr float FallTimeMs   = 300.0f;

	FAudioToolkitMeterPeakHold PeakHold;
	PeakHold.Update(0.8f, DeltaSeconds, 0.0f, FallTimeMs);

	const float ExpectedCoefficient = 1.0f - FMath::Exp(-DeltaSeconds / (FallTimeMs * 0.001f));
	const float ExpectedPeak = FMath::Lerp(0.8f, 0.2f, ExpectedCoefficient);

	TestEqual(TEXT("One fall step matches the time constant"), PeakHold.Update(0.2f, DeltaSeconds, 0.0f, FallTimeMs), ExpectedPeak, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Floor: the peak never goes below the level it is fed, and settles on it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldFloorTest, "AudioWidgetToolkit.MeterPeakHold.Floor", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldFloorTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	constexpr float Level = 0.3f;

	FAudioToolkitMeterPeakHold PeakHold;
	PeakHold.Update(0.9f, 0.05f, 0.0f, 100.0f);

	float Peak = 0.0f;

	for (int32 Step = 0; Step < 200; ++Step)
	{
		Peak = PeakHold.Update(Level, 0.05f, 0.0f, 100.0f);

		if (!TestTrue(TEXT("Peak stays at or above the level"), Peak >= Level))
		{
			break;
		}
	}

	TestEqual(TEXT("Peak settles on the level"), Peak, Level, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Zero times: a hold of 0 falls on the next lower update; a fall time of 0 snaps to the level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldZeroTimesTest, "AudioWidgetToolkit.MeterPeakHold.ZeroTimes", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldZeroTimesTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	FAudioToolkitMeterPeakHold NoHold;
	NoHold.Update(0.8f, 0.05f, 0.0f, 300.0f);

	TestTrue(TEXT("Zero hold falls on the next lower update"), NoHold.Update(0.2f, 0.05f, 0.0f, 300.0f) < 0.8f);

	FAudioToolkitMeterPeakHold NoFall;
	NoFall.Update(0.8f, 0.05f, 0.0f, 0.0f);

	TestEqual(TEXT("Zero fall time snaps to the level"), NoFall.Update(0.2f, 0.05f, 0.0f, 0.0f), 0.2f);

	return true;
}

// Reset: clears the peak and the hold, so the next update takes any level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitMeterPeakHoldResetTest, "AudioWidgetToolkit.MeterPeakHold.Reset", AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS)
bool FAudioToolkitMeterPeakHoldResetTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;

	FAudioToolkitMeterPeakHold PeakHold;
	PeakHold.Update(0.8f, 0.05f, 1000.0f, 300.0f);
	PeakHold.Reset();

	TestEqual(TEXT("Lower level is taken after a reset"), PeakHold.Update(0.2f, 0.05f, 1000.0f, 300.0f), 0.2f);

	return true;
}

#undef AUDIO_TOOLKIT_PEAK_HOLD_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
