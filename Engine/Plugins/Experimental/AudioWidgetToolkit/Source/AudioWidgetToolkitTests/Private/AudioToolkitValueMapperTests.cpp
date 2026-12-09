// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Utils/AudioToolkitValueMapper.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Audio::WidgetToolkit::Tests
{
	FAudioToolkitValueMapper MakeMapper(EAudioToolkitValueMapping InMapping, float InStart, float InEnd, float InStepSize)
	{
		const FAudioToolkitValueRange Range{ .Start = InStart, .End = InEnd };

		FAudioToolkitValueMapper Mapper;
		Mapper.Configure(InMapping, Range, InStepSize);

		return Mapper;
	}
}

#define AUDIO_TOOLKIT_MAPPER_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

// Linear mapping: travel maps proportionally onto the range, continuous mode exposes no step grid, and round-trip conversion (ToValue then ToNormalized) returns the original normalized value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperLinearTest, "AudioWidgetToolkit.ValueMapper.Linear", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperLinearTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 100.0f, 0.0f);

	TestNearlyEqual(TEXT("ToValue(0)"),   Mapper.ToValue(0.0f), 0.0f,   UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("ToValue(0.5)"), Mapper.ToValue(0.5f), 50.0f,  UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("ToValue(1)"),   Mapper.ToValue(1.0f), 100.0f, UE_KINDA_SMALL_NUMBER);

	TestEqual(TEXT("Continuous has no steps"), Mapper.GetNumSteps(), 0);
	TestEqual(TEXT("Continuous step index is INDEX_NONE"), Mapper.GetStepIndex(50.0f), static_cast<int32>(INDEX_NONE));

	for (const float NormalizedValue : { 0.0f, 0.25f, 0.5f, 1.0f })
	{
		TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(NormalizedValue)), NormalizedValue, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Start > End is an intentional inverted control: travel start reads the high value and the mapping mirrors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperInvertedRangeTest, "AudioWidgetToolkit.ValueMapper.InvertedRange", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperInvertedRangeTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Linear, 100.0f, 0.0f, 0.0f);

	TestNearlyEqual(TEXT("Travel start reads 100"), Mapper.ToValue(0.0f), 100.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Travel end reads 0"), Mapper.ToValue(1.0f), 0.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Quarter travel reads 75"), Mapper.ToValue(0.25f), 75.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(75.0f), 0.25f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// Decibels mapping: travel lerps in gain-linear space, travel start and end read exactly the range's Start and End (also with an inverted range), and round-trip conversion stays within tolerance.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperDecibelsTest, "AudioWidgetToolkit.ValueMapper.Decibels", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperDecibelsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Decibels, -160.0f, 6.0f, 0.0f);

	TestNearlyEqual(TEXT("Travel start reads -160 dB"), Mapper.ToValue(0.0f), -160.0f, 0.1f);
	TestNearlyEqual(TEXT("Travel end reads 6 dB"), Mapper.ToValue(1.0f), 6.0f, 0.01f);

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(NormalizedValue)), NormalizedValue, 1.0e-3f);
	}

	const FAudioToolkitValueMapper Inverted = MakeMapper(EAudioToolkitValueMapping::Decibels, 6.0f, -160.0f, 0.0f);

	TestNearlyEqual(TEXT("Inverted travel start reads 6 dB"), Inverted.ToValue(0.0f), 6.0f, 0.01f);
	TestNearlyEqual(TEXT("Inverted travel end reads -160 dB"), Inverted.ToValue(1.0f), -160.0f, 0.1f);

	return true;
}

// Log-frequency mapping: travel start and end read exactly the range's Start and End, round-trip conversion returns the original normalized value, and a zero start clamps to a positive minimum instead of hitting log(0).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperFrequencyTest, "AudioWidgetToolkit.ValueMapper.Frequency", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperFrequencyTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Frequency, 20.0f, 20000.0f, 0.0f);

	TestNearlyEqual(TEXT("Travel start reads 20 Hz"), Mapper.ToValue(0.0f), 20.0f, 0.01f);
	TestNearlyEqual(TEXT("Travel end reads 20 kHz"), Mapper.ToValue(1.0f), 20000.0f, 1.0f);

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(NormalizedValue)), NormalizedValue, 1.0e-3f);
	}

	// A zero start would be log(0); the mapper clamps the endpoint to a positive minimum (0.01 Hz) instead, and the sub-1 Hz decades stay mappable.
	const FAudioToolkitValueMapper ZeroStart = MakeMapper(EAudioToolkitValueMapping::Frequency, 0.0f, 20000.0f, 0.0f);

	TestNearlyEqual(TEXT("Zero-start midpoint is the clamped range's geometric mean"), ZeroStart.ToValue(0.5f), 14.142136f, 0.01f);
	TestNearlyEqual(TEXT("Sub-1 Hz round trip"), ZeroStart.ToNormalized(ZeroStart.ToValue(0.25f)), 0.25f, 1.0e-3f);

	return true;
}

// A monotonically increasing custom curve: ToValue evaluates the function directly and is exact, ToNormalized inverts it through the sampled look-up table.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomIncreasingTest, "AudioWidgetToolkit.ValueMapper.CustomIncreasing", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomIncreasingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Mapper.SetCustomMapping([](float InTravelFraction) { return InTravelFraction * InTravelFraction; });

	TestNearlyEqual(TEXT("Forward is exact"), Mapper.ToValue(0.5f), 0.25f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Inverse via LUT"), Mapper.ToNormalized(0.25f), 0.5f, 1.0e-2f);

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(NormalizedValue)), NormalizedValue, 1.0e-2f);
	}

	return true;
}

// A monotonically decreasing custom curve is honored as-is: travel start reads the high end, and ToNormalized searches the descending look-up table correctly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomDecreasingTest, "AudioWidgetToolkit.ValueMapper.CustomDecreasing", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomDecreasingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Mapper.SetCustomMapping([](float InTravelFraction) { return 1.0f - InTravelFraction; });

	TestNearlyEqual(TEXT("Travel start reads the high end"), Mapper.ToValue(0.0f), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Travel end reads the low end"), Mapper.ToValue(1.0f), 0.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Inverse via LUT"), Mapper.ToNormalized(0.3f), 0.7f, 1.0e-2f);

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(NormalizedValue)), NormalizedValue, 1.0e-2f);
	}

	return true;
}

// A direction-changing custom curve is repaired to its monotonic envelope (with a warning), and any value the envelope produces still converts to a position and back to itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomDirectionChangingTest, "AudioWidgetToolkit.ValueMapper.CustomDirectionChanging", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomDirectionChangingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	AddExpectedError(TEXT("monotonic envelope"), EAutomationExpectedErrorFlags::Contains, 1);

	// Rises to 0.5, dips to 0.25, rises again to 1: the only case that triggers the envelope repair.
	FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Mapper.SetCustomMapping([](float InTravelFraction)
	{
		if (InTravelFraction < 0.5f)
		{
			return InTravelFraction;
		}
		else if (InTravelFraction < 0.75f)
		{
			return 1.0f - InTravelFraction;
		}

		return 2.0f * InTravelFraction - 1.0f;
	});

	// The repaired mapping must be monotonically non-decreasing across the whole travel.
	float PreviousValue = Mapper.ToValue(0.0f);

	for (int32 Sample = 1; Sample <= 100; ++Sample)
	{
		const float Value = Mapper.ToValue(static_cast<float>(Sample) / 100.0f);

		TestTrue(TEXT("Envelope is non-decreasing"), Value >= PreviousValue - UE_KINDA_SMALL_NUMBER);

		PreviousValue = Value;
	}

	// Value-level round trip: whatever position a value maps to must read back as that same value.
	for (const float NormalizedValue : { 0.2f, 0.6f, 0.9f })
	{
		const float Value = Mapper.ToValue(NormalizedValue);

		TestNearlyEqual(TEXT("Value round trip on the envelope"), Mapper.ToValue(Mapper.ToNormalized(Value)), Value, 1.0e-3f);
	}

	return true;
}

// A custom curve with non-finite output is sanitized (with a warning): bad samples repeat the last finite one, so every output stays finite and conversions keep working.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomNonFiniteTest, "AudioWidgetToolkit.ValueMapper.CustomNonFinite", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomNonFiniteTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	AddExpectedError(TEXT("non-finite"), EAutomationExpectedErrorFlags::Contains, 1);

	// Sqrt is NaN below travel 0.25, covering the first quarter of the LUT including sample 0.
	FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Mapper.SetCustomMapping([](float InTravelFraction) { return FMath::Sqrt(InTravelFraction - 0.25f); });

	for (const float NormalizedValue : { 0.0f, 0.1f, 0.5f, 1.0f })
	{
		TestTrue(TEXT("Sanitized mapping stays finite"), FMath::IsFinite(Mapper.ToValue(NormalizedValue)));
	}

	TestNearlyEqual(TEXT("Non-finite region reads the held sample"), Mapper.ToValue(0.1f), 0.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Finite region maps through"), Mapper.ToValue(1.0f), 0.8660254f, 1.0e-3f);
	TestNearlyEqual(TEXT("Round trip in the finite region"), Mapper.ToNormalized(Mapper.ToValue(0.9f)), 0.9f, 1.0e-2f);

	return true;
}

// Custom mode without a mapping function is the identity (linear 0..1) map, both when no function was ever set and when a set function is cleared with null.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomNullMappingTest, "AudioWidgetToolkit.ValueMapper.CustomNullMapping", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomNullMappingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	// The configured range is ignored in Custom mapping, so a non-trivial one must not leak into the identity default.
	const FAudioToolkitValueMapper NeverSet = MakeMapper(EAudioToolkitValueMapping::Custom, -50.0f, 50.0f, 0.0f);

	TestNearlyEqual(TEXT("Never-set travel start reads 0"), NeverSet.ToValue(0.0f), 0.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Never-set midpoint reads 0.5"), NeverSet.ToValue(0.5f), 0.5f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Never-set travel end reads 1"), NeverSet.ToValue(1.0f), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Never-set round trip"), NeverSet.ToNormalized(NeverSet.ToValue(0.3f)), 0.3f, UE_KINDA_SMALL_NUMBER);

	// Clearing a set mapping with a null function resets to the identity map, including the effective range.
	FAudioToolkitValueMapper Cleared = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Cleared.SetCustomMapping([](float InTravelFraction) { return InTravelFraction * 100.0f - 50.0f; });
	Cleared.SetCustomMapping(nullptr);

	TestNearlyEqual(TEXT("Cleared effective range start"), Cleared.GetEffectiveRange().Start, 0.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Cleared effective range end"), Cleared.GetEffectiveRange().End, 1.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Cleared midpoint reads 0.5"), Cleared.ToValue(0.5f), 0.5f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Cleared round trip"), Cleared.ToNormalized(Cleared.ToValue(0.7f)), 0.7f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// CurveExponent in Decibels mode: > 1 dwells in the low-dB region without moving the travel start and end values or breaking round-trip conversion.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCurveExponentDecibelsTest, "AudioWidgetToolkit.ValueMapper.CurveExponentDecibels", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCurveExponentDecibelsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueRange Range{ .Start = -160.0f, .End = 6.0f };

	FAudioToolkitValueMapper Neutral;
	Neutral.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f);

	FAudioToolkitValueMapper Curved;
	Curved.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f, 2.0f);

	// The curve exponent never moves the endpoints.
	TestNearlyEqual(TEXT("Travel start unchanged"), Curved.ToValue(0.0f), Neutral.ToValue(0.0f), 0.01f);
	TestNearlyEqual(TEXT("Travel end unchanged"), Curved.ToValue(1.0f), Neutral.ToValue(1.0f), 0.01f);

	// CurveExponent > 1 dwells in the low-dB region: mid-travel reads lower than the neutral mapping.
	TestTrue(TEXT("CurveExponent > 1 biases toward the low end"), Curved.ToValue(0.5f) < Neutral.ToValue(0.5f));

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip under curve exponent"), Curved.ToNormalized(Curved.ToValue(NormalizedValue)), NormalizedValue, 1.0e-3f);
	}

	return true;
}

// CurveExponent in Frequency mode: > 1 gives the high frequencies more travel without moving the travel start and end values, including on inverted ranges.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCurveExponentFrequencyTest, "AudioWidgetToolkit.ValueMapper.CurveExponentFrequency", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCurveExponentFrequencyTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueRange Range{ .Start = 20.0f, .End = 20000.0f };

	FAudioToolkitValueMapper Neutral;
	Neutral.Configure(EAudioToolkitValueMapping::Frequency, Range, 0.0f);

	FAudioToolkitValueMapper Curved;
	Curved.Configure(EAudioToolkitValueMapping::Frequency, Range, 0.0f, 2.0f);

	// The curve exponent never moves the endpoints.
	TestNearlyEqual(TEXT("Travel start unchanged"), Curved.ToValue(0.0f), Neutral.ToValue(0.0f), 0.1f);
	TestNearlyEqual(TEXT("Travel end unchanged"), Curved.ToValue(1.0f), Neutral.ToValue(1.0f), 0.1f);

	// Frequency's log baseline crowds the low end, so CurveExponent > 1 gives the high frequencies more travel and mid-travel reads higher than neutral.
	TestTrue(TEXT("CurveExponent > 1 biases toward the high end"), Curved.ToValue(0.5f) > Neutral.ToValue(0.5f));

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip under curve exponent"), Curved.ToNormalized(Curved.ToValue(NormalizedValue)), NormalizedValue, 1.0e-3f);
	}

	// Inverted Frequency range with a high-end exponent: travel start and end still read exactly and round-trip conversion returns the original normalized value.
	const FAudioToolkitValueRange InvertedRange{ .Start = 20000.0f, .End = 20.0f };

	FAudioToolkitValueMapper InvertedCurved;
	InvertedCurved.Configure(EAudioToolkitValueMapping::Frequency, InvertedRange, 0.0f, 0.5f);

	TestNearlyEqual(TEXT("Inverted travel start unchanged"), InvertedCurved.ToValue(0.0f), 20000.0f, 0.1f);
	TestNearlyEqual(TEXT("Inverted travel end unchanged"), InvertedCurved.ToValue(1.0f), 20.0f, 0.1f);

	for (const float NormalizedValue : { 0.1f, 0.5f, 0.9f })
	{
		TestNearlyEqual(TEXT("Round trip under inverted exponent"), InvertedCurved.ToNormalized(InvertedCurved.ToValue(NormalizedValue)), NormalizedValue, 1.0e-3f);
	}

	return true;
}

// CurveExponent is clamped to [0.1, 10.0]: an out-of-bounds exponent behaves exactly like the nearest bound.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCurveExponentClampTest, "AudioWidgetToolkit.ValueMapper.CurveExponentClamp", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCurveExponentClampTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueRange Range{ .Start = -160.0f, .End = 6.0f };

	FAudioToolkitValueMapper AboveMax;
	AboveMax.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f, 100.0f);

	FAudioToolkitValueMapper AtMax;
	AtMax.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f, 10.0f);

	FAudioToolkitValueMapper BelowMin;
	BelowMin.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f, 0.01f);

	FAudioToolkitValueMapper AtMin;
	AtMin.Configure(EAudioToolkitValueMapping::Decibels, Range, 0.0f, 0.1f);

	for (const float NormalizedValue : { 0.25f, 0.5f, 0.75f })
	{
		TestNearlyEqual(TEXT("Above-max exponent behaves like the max bound"), AboveMax.ToValue(NormalizedValue), AtMax.ToValue(NormalizedValue), UE_KINDA_SMALL_NUMBER);
		TestNearlyEqual(TEXT("Below-min exponent behaves like the min bound"), BelowMin.ToValue(NormalizedValue), AtMin.ToValue(NormalizedValue), UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Custom mapping ignores the configured range: the curve's output defines the effective range and anchors the step grid.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperCustomRangeTest, "AudioWidgetToolkit.ValueMapper.CustomCurveDefinesRange", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperCustomRangeTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	// The configured range is ignored in Custom mapping; the curve's output defines the value range.
	FAudioToolkitValueMapper Mapper = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 0.0f);
	Mapper.SetCustomMapping([](float InTravelFraction) { return InTravelFraction * 100.0f - 50.0f; });

	TestNearlyEqual(TEXT("Travel start reads the curve start"), Mapper.ToValue(0.0f), -50.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Travel end reads the curve end"), Mapper.ToValue(1.0f), 50.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Midpoint reads the curve midpoint"), Mapper.ToValue(0.5f), 0.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Effective range start"), Mapper.GetEffectiveRange().Start, -50.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Effective range end"), Mapper.GetEffectiveRange().End, 50.0f, 1.0e-3f);
	TestNearlyEqual(TEXT("Round trip"), Mapper.ToNormalized(Mapper.ToValue(0.3f)), 0.3f, 1.0e-2f);

	// A step grid anchors at the travel start of the curve's output range.
	FAudioToolkitValueMapper Discrete = MakeMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f, 10.0f);
	Discrete.SetCustomMapping([](float InTravelFraction) { return InTravelFraction * 100.0f - 50.0f; });

	TestEqual(TEXT("Grid spans the curve range"), Discrete.GetNumSteps(), 11);
	TestNearlyEqual(TEXT("Travel end lands on the last step"), Discrete.ToValue(1.0f), 50.0f, 1.0e-3f);

	return true;
}

// The step grid quantizes values and indices on a MIDI-note-style grid, tops out at the last full step, and honors inverted ranges.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperStepGridTest, "AudioWidgetToolkit.ValueMapper.StepGrid", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperStepGridTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper MIDINoteMapper = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 127.0f, 1.0f);

	TestEqual(TEXT("MIDI grid has 128 steps"), MIDINoteMapper.GetNumSteps(), 128);
	TestNearlyEqual(TEXT("Travel end lands on 127"), MIDINoteMapper.ToValue(1.0f), 127.0f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("64.2 snaps to index 64"), MIDINoteMapper.GetStepIndex(64.2f), 64);
	TestNearlyEqual(TEXT("Index 64 reads 64"), MIDINoteMapper.GetValueForStepIndex(64), 64.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Index clamps high"), MIDINoteMapper.GetValueForStepIndex(500), 127.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Index clamps low"), MIDINoteMapper.GetValueForStepIndex(-5), 0.0f, UE_KINDA_SMALL_NUMBER);

	// A non-multiple range tops out at the last full step.
	const FAudioToolkitValueMapper Coarse = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 127.0f, 2.0f);

	TestEqual(TEXT("Step 2 grid has 64 steps"), Coarse.GetNumSteps(), 64);
	TestNearlyEqual(TEXT("Travel end tops out at 126"), Coarse.ToValue(1.0f), 126.0f, UE_KINDA_SMALL_NUMBER);

	// Steps with no exact float32 representation keep the top grid point on exact-multiple ranges.
	const FAudioToolkitValueMapper Fractional = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 1.0f, 0.1f);

	TestEqual(TEXT("Step 0.1 grid has 11 steps"), Fractional.GetNumSteps(), 11);
	TestNearlyEqual(TEXT("Travel end lands on 1"), Fractional.ToValue(1.0f), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Range maximum is the last index"), Fractional.GetStepIndex(1.0f), 10);

	const FAudioToolkitValueMapper ThirdSteps = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 0.9f, 0.3f);

	TestEqual(TEXT("Step 0.3 grid has 4 steps"), ThirdSteps.GetNumSteps(), 4);
	TestNearlyEqual(TEXT("Travel end lands on 0.9"), ThirdSteps.ToValue(1.0f), 0.9f, UE_KINDA_SMALL_NUMBER);

	// Inverted discrete range: index 0 is travel start.
	const FAudioToolkitValueMapper Inverted = MakeMapper(EAudioToolkitValueMapping::Linear, 100.0f, 0.0f, 10.0f);

	TestNearlyEqual(TEXT("Inverted index 3 reads 70"), Inverted.GetValueForStepIndex(3), 70.0f, UE_KINDA_SMALL_NUMBER);
	TestEqual(TEXT("Inverted 70 is index 3"), Inverted.GetStepIndex(70.0f), 3);

	return true;
}

// Step-grid edge cases: an oversized step, a negative (continuous) step, equal endpoints, and a narrow non-degenerate range all stay safe and predictable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperStepEdgeTest, "AudioWidgetToolkit.ValueMapper.StepEdge", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperStepEdgeTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	// A step larger than the range leaves only the start.
	const FAudioToolkitValueMapper Oversized = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 127.0f, 200.0f);

	TestEqual(TEXT("Oversized step leaves one grid point"), Oversized.GetNumSteps(), 1);
	TestNearlyEqual(TEXT("Everything snaps to the start"), Oversized.ToValue(0.7f), 0.0f, UE_KINDA_SMALL_NUMBER);

	// A negative step is an authoring accident and means continuous.
	const FAudioToolkitValueMapper Negative = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 127.0f, -1.0f);

	TestFalse(TEXT("Negative step is continuous"), Negative.IsDiscrete());
	TestEqual(TEXT("Negative step has INDEX_NONE indices"), Negative.GetStepIndex(64.0f), static_cast<int32>(INDEX_NONE));

	// Equal endpoints are degenerate but safe.
	const FAudioToolkitValueMapper Degenerate = MakeMapper(EAudioToolkitValueMapping::Linear, 5.0f, 5.0f, 0.0f);

	TestNearlyEqual(TEXT("Degenerate range reads the constant"), Degenerate.ToValue(0.3f), 5.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Degenerate inverse maps to travel start"), Degenerate.ToNormalized(5.0f), 0.0f, UE_KINDA_SMALL_NUMBER);

	// A range narrower than any absolute tolerance is still a real span and normalizes across its full travel.
	const FAudioToolkitValueMapper Narrow = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 5.0e-5f, 0.0f);

	TestNearlyEqual(TEXT("Narrow range travel end"), Narrow.ToNormalized(5.0e-5f), 1.0f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Narrow range midpoint"), Narrow.ToNormalized(2.5e-5f), 0.5f, UE_KINDA_SMALL_NUMBER);

	return true;
}

// ToNormalizedContinuous skips the step-grid snap ToNormalized applies, clamps to the range, and matches ToNormalized exactly on a continuous mapper.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperToNormalizedContinuousTest, "AudioWidgetToolkit.ValueMapper.ToNormalizedContinuous", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperToNormalizedContinuousTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	// Grid 0, 4, 8: ToNormalized snaps 6 to 8.
	const FAudioToolkitValueMapper Discrete = MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 10.0f, 4.0f);

	TestNearlyEqual(TEXT("Snapped"), Discrete.ToNormalized(6.0f), 0.8f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Unsnapped"), Discrete.ToNormalizedContinuous(6.0f), 0.6f, UE_KINDA_SMALL_NUMBER);
	TestNearlyEqual(TEXT("Clamped above range"), Discrete.ToNormalizedContinuous(12.0f), 1.0f, UE_KINDA_SMALL_NUMBER);

	FAudioToolkitValueMapper DecibelsMapper;
	DecibelsMapper.Configure(EAudioToolkitValueMapping::Decibels, FAudioToolkitValueRange{ .Start = -60.0f, .End = 6.0f }, 0.0f, 3.0f);

	for (const float Value : { -60.0f, -24.0f, -6.0f, 0.0f, 6.0f })
	{
		TestNearlyEqual(TEXT("Continuous mapper matches ToNormalized"), DecibelsMapper.ToNormalizedContinuous(Value), DecibelsMapper.ToNormalized(Value), UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// The accessors report the configured mapping and step size; a negative step reads 0, the continuous marker.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitValueMapperAccessorsTest, "AudioWidgetToolkit.ValueMapper.Accessors", AUDIO_TOOLKIT_MAPPER_TEST_FLAGS)
bool FAudioToolkitValueMapperAccessorsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::Tests;

	const FAudioToolkitValueMapper Frequency = MakeMapper(EAudioToolkitValueMapping::Frequency, 20.0f, 20000.0f, 0.0f);

	TestTrue(TEXT("Mapping is Frequency"), Frequency.GetMapping() == EAudioToolkitValueMapping::Frequency);
	TestEqual(TEXT("Continuous step is 0"), Frequency.GetStepSize(), 0.0f);

	TestEqual(TEXT("Step reads back"), MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 10.0f, 0.5f).GetStepSize(), 0.5f);
	TestEqual(TEXT("Negative step reads 0"), MakeMapper(EAudioToolkitValueMapping::Linear, 0.0f, 10.0f, -1.0f).GetStepSize(), 0.0f);

	return true;
}

#undef AUDIO_TOOLKIT_MAPPER_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
