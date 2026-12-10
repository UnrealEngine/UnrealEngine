// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/AnyOf.h"
#include "Internationalization/Internationalization.h"
#include "Misc/AutomationTest.h"
#include "Utils/AudioToolkitRulerTicks.h"
#include "Utils/AudioToolkitValueMapper.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate
{
	// Every label measures this many slate units along the travel axis.
	constexpr float FakeLabelExtent = 10.0f;

	struct FMapperCase
	{
		const TCHAR* Name = nullptr;
		FAudioToolkitValueMapper Mapper;
	};

	struct FTicksCase
	{
		const TCHAR* Name = nullptr;
		TArray<FAudioToolkitRulerTick> Ticks;
	};

	// Labels format for the current culture; tests that compare label text pin English for their scope.
	struct FScopedEnglishCulture
	{
		FScopedEnglishCulture()
		{
			FInternationalization::Get().BackupCultureState(OriginalCultureState);
			FInternationalization::Get().SetCurrentCulture(TEXT("en"));
		}

		~FScopedEnglishCulture()
		{
			FInternationalization::Get().RestoreCultureState(OriginalCultureState);
		}

		FInternationalization::FCultureStateSnapshot OriginalCultureState;
	};

	FAudioToolkitValueMapper MakeRulerMapper(EAudioToolkitValueMapping InMapping, float InStart, float InEnd, float InStepSize = 0.0f, float InCurveExponent = 1.0f)
	{
		FAudioToolkitValueMapper Mapper;
		Mapper.Configure(InMapping, FAudioToolkitValueRange{ .Start = InStart, .End = InEnd }, InStepSize, InCurveExponent);

		return Mapper;
	}

	TArray<FAudioToolkitRulerTick> BuildTestTicks(const FAudioToolkitValueMapper& InMapper, const FAudioToolkitRulerTickParams& InParams)
	{
		return BuildRulerTicks(InMapper, InParams, [](const FString& InLabel) { return FakeLabelExtent; });
	}

	bool ContainsValue(const TArray<FAudioToolkitRulerTick>& InTicks, float InValue)
	{
		return Algo::AnyOf(InTicks, [InValue](const FAudioToolkitRulerTick& InTick) { return FMath::IsNearlyEqual(InTick.Value, InValue, 1.0e-3f); });
	}

	void TestLabelsDistinct(FAutomationTestBase& InTest, const TCHAR* InCaseName, const TArray<FAudioToolkitRulerTick>& InTicks)
	{
		TSet<FString> Labels;

		for (const FAudioToolkitRulerTick& Tick : InTicks)
		{
			bool bAlreadyInSet = false;
			Labels.Add(Tick.Label, &bAlreadyInSet);

			InTest.TestFalse(FString::Printf(TEXT("%s: label '%s' repeats"), InCaseName, *Tick.Label), bAlreadyInSet);
		}
	}
}

#define AUDIO_TOOLKIT_RULER_TEST_FLAGS (EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

// Every hash sits exactly where the mapper puts its value (no grid snap), for every mapping mode, curve exponents, inverted ranges, and custom curves in both directions; travel insets offset the hash positions.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerPositionsMatchMapperTest, "AudioWidgetToolkit.Ruler.PositionsMatchMapper", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerPositionsMatchMapperTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	FAudioToolkitValueMapper CustomIncreasing = MakeRulerMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f);
	CustomIncreasing.SetCustomMapping([](float InTravel) { return 10.0f * InTravel * InTravel; });

	FAudioToolkitValueMapper CustomDecreasing = MakeRulerMapper(EAudioToolkitValueMapping::Custom, 0.0f, 1.0f);
	CustomDecreasing.SetCustomMapping([](float InTravel) { return 50.0f * (1.0f - InTravel); });

	const TArray<FMapperCase> Cases = {
		{ TEXT("Linear"),                MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 100.0f) },
		{ TEXT("Inverted linear"),       MakeRulerMapper(EAudioToolkitValueMapping::Linear, 100.0f, 0.0f) },
		{ TEXT("Decibels exponent 0.5"), MakeRulerMapper(EAudioToolkitValueMapping::Decibels, -60.0f, 6.0f, 0.0f, 0.5f) },
		{ TEXT("Decibels exponent 3"),   MakeRulerMapper(EAudioToolkitValueMapping::Decibels, -60.0f, 6.0f, 0.0f, 3.0f) },
		{ TEXT("Inverted decibels"),     MakeRulerMapper(EAudioToolkitValueMapping::Decibels, 6.0f, -60.0f) },
		{ TEXT("Frequency"),             MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 20.0f, 20000.0f) },
		{ TEXT("Custom increasing"),     CustomIncreasing },
		{ TEXT("Custom decreasing"),     CustomDecreasing } };

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength     = 400.0f,
		.TravelStartInset = 10.0f,
		.TravelEndInset   = 30.0f,
		.MinSpacing       = 20.0f,
		.bShowLabels      = false };

	constexpr float TravelLength = 360.0f;

	for (const FMapperCase& Case : Cases)
	{
		const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(Case.Mapper, Params);

		TestTrue(FString::Printf(TEXT("%s: has several ticks"), Case.Name), Ticks.Num() > 1);

		for (int32 Index = 0; Index < Ticks.Num(); ++Index)
		{
			const FAudioToolkitRulerTick& Tick = Ticks[Index];

			TestNearlyEqual(FString::Printf(TEXT("%s: position of %f"), Case.Name, Tick.Value), Tick.NormalizedPosition, Case.Mapper.ToNormalizedContinuous(Tick.Value), UE_KINDA_SMALL_NUMBER);
			TestNearlyEqual(FString::Printf(TEXT("%s: hash travel position of %f"), Case.Name, Tick.Value), Tick.HashTravelPosition, 10.0f + Tick.NormalizedPosition * TravelLength, 1.0e-3f);

			if (Index > 0)
			{
				TestTrue(FString::Printf(TEXT("%s: sorted by travel"), Case.Name), Tick.HashTravelPosition > Ticks[Index - 1].HashTravelPosition);
			}
		}
	}

	return true;
}

// Continuous Frequency auto spacing uses 1-2-5 per decade with abbreviated thousands, and sub-1 Hz values keep their decimals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerFrequencyDecadesTest, "AudioWidgetToolkit.Ruler.FrequencyDecades", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerFrequencyDecadesTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 2000.0f,
		.MinSpacing   = 1.0f,
		.bShowLabels  = true };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 20.0f, 20000.0f), Params);

	const TArray<float> ExpectedValues = { 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f };
	const TArray<FString> ExpectedLabels = { TEXT("20"), TEXT("50"), TEXT("100"), TEXT("200"), TEXT("500"), TEXT("1k"), TEXT("2k"), TEXT("5k"), TEXT("10k"), TEXT("20k") };

	if (TestEqual(TEXT("Decade tick count"), Ticks.Num(), ExpectedValues.Num()))
	{
		for (int32 Index = 0; Index < Ticks.Num(); ++Index)
		{
			TestNearlyEqual(TEXT("Decade value"), Ticks[Index].Value, ExpectedValues[Index], 1.0e-2f);
			TestEqual(TEXT("Decade label"), Ticks[Index].Label, ExpectedLabels[Index]);
		}
	}

	// Sub-1 Hz range.
	const TArray<FAudioToolkitRulerTick> LowTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 0.1f, 10.0f), Params);

	for (const float Value : { 0.1f, 0.2f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f })
	{
		TestTrue(FString::Printf(TEXT("Sub-1 Hz range contains %f"), Value), ContainsValue(LowTicks, Value));
	}

	if (TestTrue(TEXT("Sub-1 Hz range has ticks"), LowTicks.Num() > 0))
	{
		TestEqual(TEXT("Sub-1 Hz label keeps its decimal"), LowTicks[0].Label, FString(TEXT("0.1")));
	}

	// A range with no 1-2-5 value inside falls back to the auto grid.
	const TArray<FAudioToolkitRulerTick> NarrowTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 300.0f, 450.0f), Params);

	TestTrue(TEXT("Narrow range has several ticks"), NarrowTicks.Num() > 1);
	TestTrue(TEXT("Narrow range keeps its bottom"), ContainsValue(NarrowTicks, 300.0f));
	TestTrue(TEXT("Narrow range keeps its top"), ContainsValue(NarrowTicks, 450.0f));

	return true;
}

// Auto spacing on an even mapping picks the finest round step whose hashes and labels all fit, so the hashes stay evenly spaced instead of being thinned unevenly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerEvenSpacingTest, "AudioWidgetToolkit.Ruler.EvenSpacing", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerEvenSpacingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	// Labels need 10 + 2 units each, so the step must cover 12 units of travel: 19980 * 12 / 400 = 599.4, rounded up to 1000.
	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 400.0f,
		.MinSpacing   = 6.0f,
		.bShowLabels  = true };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 20.0f, 20000.0f), Params);

	if (TestEqual(TEXT("Every multiple of 1000 in range"), Ticks.Num(), 20))
	{
		TestNearlyEqual(TEXT("First tick"), Ticks[0].Value, 1000.0f, UE_KINDA_SMALL_NUMBER);

		const float FirstGap = Ticks[1].HashTravelPosition - Ticks[0].HashTravelPosition;

		for (int32 Index = 2; Index < Ticks.Num(); ++Index)
		{
			TestNearlyEqual(TEXT("Even gap"), Ticks[Index].HashTravelPosition - Ticks[Index - 1].HashTravelPosition, FirstGap, 1.0e-2f);
		}
	}

	return true;
}

// A fixed step is anchored at 0, not at the range start, so 0 lands on a hash.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerFixedStepTest, "AudioWidgetToolkit.Ruler.FixedStepAnchoredAtZero", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerFixedStepTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 1000.0f,
		.Step         = 6.0f,
		.MinSpacing   = 1.0f,
		.bShowLabels  = false };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, -57.0f, 6.0f), Params);

	// -54, -48, ..., 0, 6
	if (TestEqual(TEXT("Tick count"), Ticks.Num(), 11))
	{
		TestNearlyEqual(TEXT("First tick"), Ticks[0].Value, -54.0f, UE_KINDA_SMALL_NUMBER);
		TestNearlyEqual(TEXT("Last tick"), Ticks.Last().Value, 6.0f, UE_KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Zero label"), Ticks[9].Label, FString(TEXT("0")));
		TestEqual(TEXT("Negative label"), Ticks[0].Label, FString(TEXT("-54")));
	}

	return true;
}

// On a discrete mapper, auto hashes are multiples of the grid step anchored at the travel-start value, including the top value of a float-inexact grid and an inverted range.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerDiscreteGridTest, "AudioWidgetToolkit.Ruler.DiscreteGridAligned", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerDiscreteGridTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 300.0f,
		.MinSpacing   = 30.0f,
		.bShowLabels  = false };

	// Minimum step 9 * 30 / 300 = 0.9 = 3 grid steps, rounded up to 5 grid steps = 1.5.
	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 9.0f, 0.3f), Params);

	TestEqual(TEXT("Tick count"), Ticks.Num(), 7);
	TestTrue(TEXT("Top grid value present"), ContainsValue(Ticks, 9.0f));

	for (const FAudioToolkitRulerTick& Tick : Ticks)
	{
		const float GridIndex = Tick.Value / 0.3f;

		TestNearlyEqual(FString::Printf(TEXT("%f is on the grid"), Tick.Value), GridIndex, FMath::RoundToFloat(GridIndex), 1.0e-3f);
	}

	// Inverted: the grid is anchored at the travel-start value 8.9, so hashes are 8.9 - N * 1.5.
	const TArray<FAudioToolkitRulerTick> InvertedTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 8.9f, 0.0f, 0.3f), Params);

	TestTrue(TEXT("Inverted has ticks"), InvertedTicks.Num() > 0);
	TestTrue(TEXT("Inverted anchor value present"), ContainsValue(InvertedTicks, 8.9f));

	for (const FAudioToolkitRulerTick& Tick : InvertedTicks)
	{
		const float GridIndex = (8.9f - Tick.Value) / 0.3f;

		TestNearlyEqual(FString::Printf(TEXT("Inverted %f is on the grid"), Tick.Value), GridIndex, FMath::RoundToFloat(GridIndex), 1.0e-3f);
	}

	return true;
}

// Kept hashes respect MinSpacing, kept labels never overlap, and every label centers on its hash, even where a strong curve compresses values.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerNoOverlapTest, "AudioWidgetToolkit.Ruler.NoOverlap", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerNoOverlapTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	constexpr float WidgetLength = 200.0f;
	constexpr float MinSpacing = 16.0f;

	const FAudioToolkitRulerTickParams AutoParams{
		.WidgetLength = WidgetLength,
		.MinSpacing   = MinSpacing,
		.bShowLabels  = true };

	const FAudioToolkitRulerTickParams DenseFixedParams{
		.WidgetLength = WidgetLength,
		.Step         = 1.0f,
		.MinSpacing   = MinSpacing,
		.bShowLabels  = true };

	const TArray<FTicksCase> Cases = {
		{ TEXT("Decibels exponent 3"), BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Decibels, -60.0f, 6.0f, 0.0f, 3.0f), AutoParams) },
		{ TEXT("Dense fixed step"),    BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, -60.0f, 0.0f), DenseFixedParams) } };

	for (const FTicksCase& Case : Cases)
	{
		TestTrue(FString::Printf(TEXT("%s: has ticks"), Case.Name), Case.Ticks.Num() > 0);

		for (int32 Index = 0; Index < Case.Ticks.Num(); ++Index)
		{
			const FAudioToolkitRulerTick& Tick = Case.Ticks[Index];

			TestNearlyEqual(FString::Printf(TEXT("%s: label centered on its hash"), Case.Name), Tick.LabelTravelStart + 0.5f * Tick.LabelTravelExtent, Tick.HashTravelPosition, 1.0e-3f);

			if (Index > 0)
			{
				const FAudioToolkitRulerTick& Previous = Case.Ticks[Index - 1];

				TestTrue(FString::Printf(TEXT("%s: hashes at least MinSpacing apart"), Case.Name), Tick.HashTravelPosition - Previous.HashTravelPosition >= MinSpacing - 1.0e-3f);
				TestTrue(FString::Printf(TEXT("%s: labels do not overlap"), Case.Name), Previous.LabelTravelStart + Previous.LabelTravelExtent <= Tick.LabelTravelStart + 1.0e-3f);
			}
		}
	}

	return true;
}

// End labels center on their hashes and overhang the widget ends (the owner reserves that room), so they never crowd their neighbors.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerEndLabelOverhangTest, "AudioWidgetToolkit.Ruler.EndLabelOverhang", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerEndLabelOverhangTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	// 1 slate unit per value unit. The 0 label is [-5, 5], the 20 label [15, 25], the 100 label [95, 105].
	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 100.0f,
		.Step         = 20.0f,
		.MinSpacing   = 1.0f,
		.bShowLabels  = true };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 100.0f), Params);

	if (TestEqual(TEXT("Every multiple of 20 kept"), Ticks.Num(), 6))
	{
		TestNearlyEqual(TEXT("Start label overhangs the start edge"), Ticks[0].LabelTravelStart, -5.0f, UE_KINDA_SMALL_NUMBER);
		TestNearlyEqual(TEXT("End label overhangs the end edge"), Ticks.Last().LabelTravelStart + Ticks.Last().LabelTravelExtent, 105.0f, UE_KINDA_SMALL_NUMBER);
	}

	return true;
}

// Decibels mapping crowds the low end (dB is placed by linear amplitude), so no round step fits evenly; the scale keeps
// the range ends and round values that fit instead of collapsing to a two-hash even scale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerCompressedMappingTest, "AudioWidgetToolkit.Ruler.CompressedMapping", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerCompressedMappingTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 300.0f,
		.MinSpacing   = 10.0f,
		.bShowLabels  = true };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Decibels, -60.0f, 0.0f), Params);

	TestTrue(TEXT("More than a two-hash scale"), Ticks.Num() > 3);
	TestTrue(TEXT("Range bottom kept"), ContainsValue(Ticks, -60.0f));
	TestTrue(TEXT("Range top kept"), ContainsValue(Ticks, 0.0f));

	return true;
}

// Degenerate inputs stay safe: empty travel, empty range, a fixed step with no multiple in range (which keeps the range ends), a runaway fine step, sub-1 MinSpacing, and a widget too short for more than one label.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerEdgeInputsTest, "AudioWidgetToolkit.Ruler.EdgeInputs", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerEdgeInputsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FAudioToolkitValueMapper Linear = MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 100.0f);

	TestEqual(TEXT("Zero length"), BuildTestTicks(Linear, FAudioToolkitRulerTickParams{ .WidgetLength = 0.0f }).Num(), 0);
	TestEqual(TEXT("Insets consume the length"), BuildTestTicks(Linear, FAudioToolkitRulerTickParams{ .WidgetLength = 40.0f, .TravelStartInset = 20.0f, .TravelEndInset = 20.0f }).Num(), 0);
	TestEqual(TEXT("Zero-span range"), BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 5.0f, 5.0f), FAudioToolkitRulerTickParams{ .WidgetLength = 100.0f }).Num(), 0);
	const TArray<FAudioToolkitRulerTick> NoMultipleTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.31f, 0.33f), FAudioToolkitRulerTickParams{ .WidgetLength = 100.0f, .Step = 10.0f });

	TestEqual(TEXT("No multiple in range keeps the range ends"), NoMultipleTicks.Num(), 2);
	TestTrue(TEXT("No multiple in range keeps the bottom"), ContainsValue(NoMultipleTicks, 0.31f));
	TestTrue(TEXT("No multiple in range keeps the top"), ContainsValue(NoMultipleTicks, 0.33f));

	const TArray<FAudioToolkitRulerTick> FineTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 1000.0f), FAudioToolkitRulerTickParams{ .WidgetLength = 100000.0f, .Step = 0.001f, .MinSpacing = 1.0f, .bShowLabels = false });

	TestTrue(TEXT("Runaway fine step still yields ticks"), FineTicks.Num() > 0);
	TestTrue(TEXT("Runaway fine step is capped"), FineTicks.Num() <= 512);

	const TArray<FAudioToolkitRulerTick> ZeroSpacingTicks = BuildTestTicks(Linear, FAudioToolkitRulerTickParams{ .WidgetLength = 100.0f, .MinSpacing = 0.0f, .bShowLabels = false });

	TestTrue(TEXT("Sub-1 MinSpacing yields ticks"), ZeroSpacingTicks.Num() > 0);
	TestTrue(TEXT("Sub-1 MinSpacing is treated as 1"), ZeroSpacingTicks.Num() <= 101);

	TestTrue(TEXT("Short widget keeps a hash"), BuildTestTicks(Linear, FAudioToolkitRulerTickParams{ .WidgetLength = 30.0f, .MinSpacing = 24.0f, .bShowLabels = true }).Num() >= 1);

	return true;
}

// A range finer than the 3-decimal labels never repeats a label, for the auto step and for a fixed step below 0.001.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerDistinctLabelsTest, "AudioWidgetToolkit.Ruler.DistinctLabels", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerDistinctLabelsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FAudioToolkitValueMapper FineRange = MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 0.002f);

	const TArray<FTicksCase> Cases = {
		{ TEXT("Auto step"),  BuildTestTicks(FineRange, FAudioToolkitRulerTickParams{ .WidgetLength = 400.0f, .MinSpacing = 20.0f, .bShowLabels = true }) },
		{ TEXT("Fixed step"), BuildTestTicks(FineRange, FAudioToolkitRulerTickParams{ .WidgetLength = 400.0f, .Step = 0.0005f, .MinSpacing = 20.0f, .bShowLabels = true }) } };

	for (const FTicksCase& Case : Cases)
	{
		TestLabelsDistinct(*this, Case.Name, Case.Ticks);

		// Exact checks: ContainsValue's 1e-3 tolerance would accept the 0.001 tick as either end.
		const bool bKeepsBothEnds = Case.Ticks.Num() >= 2 && FMath::IsNearlyZero(Case.Ticks[0].Value) && FMath::IsNearlyEqual(Case.Ticks.Last().Value, 0.002f);

		TestTrue(FString::Printf(TEXT("%s: keeps both ends"), Case.Name), bKeepsBothEnds);
	}

	// Frequency labels from 1000 up show 3 decimals of kHz, so a sub-1 Hz grid step would repeat them.
	const FAudioToolkitValueMapper KiloRange = MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 1000.0f, 1001.0f);

	const TArray<FTicksCase> KiloCases = {
		{ TEXT("Frequency auto step"),  BuildTestTicks(KiloRange, FAudioToolkitRulerTickParams{ .WidgetLength = 400.0f, .MinSpacing = 20.0f, .bShowLabels = true }) },
		{ TEXT("Frequency fixed step"), BuildTestTicks(KiloRange, FAudioToolkitRulerTickParams{ .WidgetLength = 400.0f, .Step = 0.1f, .MinSpacing = 20.0f, .bShowLabels = true }) } };

	for (const FTicksCase& Case : KiloCases)
	{
		TestTrue(FString::Printf(TEXT("%s: has several ticks"), Case.Name), Case.Ticks.Num() > 1);
		TestLabelsDistinct(*this, Case.Name, Case.Ticks);
	}

	return true;
}

// A range far from the grid anchor, compared with the step, only gets on-grid hashes; an off-grid range end gets none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerFarFromAnchorTest, "AudioWidgetToolkit.Ruler.FarFromAnchor", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerFarFromAnchorTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	// Grid indices around 10000: 1000.1, 1000.2, ..., 1010.0.
	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 1000.0f,
		.Step         = 0.1f,
		.MinSpacing   = 1.0f,
		.bShowLabels  = false };

	const TArray<FAudioToolkitRulerTick> Ticks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 1000.05f, 1010.05f), Params);

	TestEqual(TEXT("Tick count"), Ticks.Num(), 100);

	for (const FAudioToolkitRulerTick& Tick : Ticks)
	{
		const float GridIndex = Tick.Value * 10.0f;

		TestNearlyEqual(FString::Printf(TEXT("%f is on the grid"), Tick.Value), GridIndex, FMath::RoundToFloat(GridIndex), 1.0e-2f);
	}

	return true;
}

// Label text: fixed decimals, no negative zero, optional units, and per-value decimals with abbreviated thousands for Frequency.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerLabelFormatTest, "AudioWidgetToolkit.Ruler.LabelFormat", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerLabelFormatTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;

	TestEqual(TEXT("Integer"), FormatRulerLabel(-6.0, 0, EAudioToolkitValueMapping::Linear, FString()), FString(TEXT("-6")));
	TestEqual(TEXT("One decimal"), FormatRulerLabel(0.5, 1, EAudioToolkitValueMapping::Linear, FString()), FString(TEXT("0.5")));
	TestEqual(TEXT("Zero padded"), FormatRulerLabel(1.0, 1, EAudioToolkitValueMapping::Linear, FString()), FString(TEXT("1.0")));
	TestEqual(TEXT("No negative zero"), FormatRulerLabel(-0.0001, 0, EAudioToolkitValueMapping::Linear, FString()), FString(TEXT("0")));
	TestEqual(TEXT("Units"), FormatRulerLabel(-6.0, 0, EAudioToolkitValueMapping::Decibels, TEXT("dB")), FString(TEXT("-6 dB")));
	TestEqual(TEXT("Frequency thousands"), FormatRulerLabel(2500.0, 0, EAudioToolkitValueMapping::Frequency, FString()), FString(TEXT("2.5k")));
	TestEqual(TEXT("Frequency thousands with units"), FormatRulerLabel(20000.0, 0, EAudioToolkitValueMapping::Frequency, TEXT("Hz")), FString(TEXT("20k Hz")));
	TestEqual(TEXT("Frequency below 1000"), FormatRulerLabel(50.0, 0, EAudioToolkitValueMapping::Frequency, FString()), FString(TEXT("50")));
	TestEqual(TEXT("Frequency below 1 Hz"), FormatRulerLabel(0.2, 0, EAudioToolkitValueMapping::Frequency, FString()), FString(TEXT("0.2")));

	return true;
}

// Label formatter: a bound formatter supplies the text, the units suffix still follows it, Frequency values carry their own
// decimals, and hashes stay where the mapper puts them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerLabelFormatterTest, "AudioWidgetToolkit.Ruler.LabelFormatter", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerLabelFormatterTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;

	const FAudioToolkitRulerLabelFormatter Formatter = [](double InValue, int32 InDecimals)
	{
		return FString::Printf(TEXT("<%d>"), static_cast<int32>(FMath::RoundToInt(InValue * 10.0)));
	};

	TestEqual(TEXT("Formatter text"), FormatRulerLabel(0.5, 1, EAudioToolkitValueMapping::Linear, FString(), Formatter), FString(TEXT("<5>")));
	TestEqual(TEXT("Formatter text with units"), FormatRulerLabel(0.5, 1, EAudioToolkitValueMapping::Linear, TEXT("dB"), Formatter), FString(TEXT("<5> dB")));
	TestEqual(TEXT("Unbound formatter keeps the default"), FormatRulerLabel(0.5, 1, EAudioToolkitValueMapping::Linear, FString(), FAudioToolkitRulerLabelFormatter()), FString(TEXT("0.5")));

	const FAudioToolkitRulerLabelFormatter DecimalsFormatter = [](double InValue, int32 InDecimals) { return FString::FromInt(InDecimals); };

	TestEqual(TEXT("Frequency below 1 Hz decimals"), FormatRulerLabel(0.2, 0, EAudioToolkitValueMapping::Frequency, FString(), DecimalsFormatter), FString(TEXT("1")));
	TestEqual(TEXT("Frequency thousands decimals"), FormatRulerLabel(2000.0, 2, EAudioToolkitValueMapping::Frequency, FString(), DecimalsFormatter), FString(TEXT("0")));
	TestEqual(TEXT("Frequency thousands count decimals on the value passed"), FormatRulerLabel(12345.0, 0, EAudioToolkitValueMapping::Frequency, FString(), DecimalsFormatter), FString(TEXT("0")));
	TestEqual(TEXT("Frequency thousands keep their own fraction"), FormatRulerLabel(12345.5, 0, EAudioToolkitValueMapping::Frequency, FString(), DecimalsFormatter), FString(TEXT("1")));

	const FAudioToolkitValueMapper Mapper = MakeRulerMapper(EAudioToolkitValueMapping::Linear, -1.0f, 1.0f);

	FAudioToolkitRulerTickParams Params;
	Params.WidgetLength = 200.0f;
	Params.Step = 0.5f;

	const TArray<FAudioToolkitRulerTick> DefaultTicks = BuildTestTicks(Mapper, Params);

	TestEqual(TEXT("Default hash count"), DefaultTicks.Num(), 5);

	Params.LabelFormatter = Formatter;
	const TArray<FAudioToolkitRulerTick> FormattedTicks = BuildTestTicks(Mapper, Params);

	if (TestEqual(TEXT("Same hash count"), FormattedTicks.Num(), DefaultTicks.Num()))
	{
		for (int32 Index = 0; Index < FormattedTicks.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("Hash %d keeps its position"), Index), FormattedTicks[Index].HashTravelPosition, DefaultTicks[Index].HashTravelPosition);
			TestEqual(FString::Printf(TEXT("Hash %d label from the formatter"), Index), FormattedTicks[Index].Label, FString::Printf(TEXT("<%d>"), FMath::RoundToInt(FormattedTicks[Index].Value * 10.0f)));
		}
	}

	return true;
}

// Auto spacing with labels wide against the travel keeps the range ends when the rounded step misses every grid value, as
// a fixed step larger than the range does, and a formatter on a discrete mapper only sees grid values, the range ends included.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerWideLabelsTest, "AudioWidgetToolkit.Ruler.WideLabels", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerWideLabelsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FAudioToolkitRulerTickParams Params{
		.WidgetLength = 100.0f,
		.MinSpacing   = 10.0f,
		.bShowLabels  = true };

	// Minimum step 0.8 * 82 / 100 = 0.656, rounded up to 1: no integer in 0.1..0.9.
	const TArray<FAudioToolkitRulerTick> Ticks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.1f, 0.9f), Params, [](const FString& InLabel) { return 80.0f; });

	TestTrue(TEXT("Keeps the bottom"), ContainsValue(Ticks, 0.1f));
	TestTrue(TEXT("Keeps the top"), ContainsValue(Ticks, 0.9f));

	// A fixed step larger than the range misses every value in it the same way.
	FAudioToolkitRulerTickParams FixedStepParams = Params;
	FixedStepParams.Step = 1.0f;

	const TArray<FAudioToolkitRulerTick> FixedStepTicks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.1f, 0.9f), FixedStepParams, [](const FString& InLabel) { return 10.0f; });

	TestTrue(TEXT("Fixed step keeps the bottom"), ContainsValue(FixedStepTicks, 0.1f));
	TestTrue(TEXT("Fixed step keeps the top"), ContainsValue(FixedStepTicks, 0.9f));

	TArray<double> FormattedValues;

	FAudioToolkitRulerTickParams DiscreteParams = Params;
	DiscreteParams.WidgetLength = 400.0f;
	DiscreteParams.LabelFormatter = [&FormattedValues](double InValue, int32 InDecimals)
	{
		FormattedValues.Add(InValue);
		return FString::Printf(TEXT("%d"), FMath::RoundToInt32(InValue));
	};

	const TArray<FAudioToolkitRulerTick> DiscreteTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 3.9f, 1.0f), DiscreteParams);

	TestTrue(TEXT("Discrete has hashes"), DiscreteTicks.Num() > 0);
	TestTrue(TEXT("Formatter was called"), FormattedValues.Num() > 0);

	for (const double Value : FormattedValues)
	{
		TestTrue(FString::Printf(TEXT("Formatted %f is on the grid"), Value), Value >= 0.0 && Value <= 3.0 && FMath::IsNearlyEqual(Value, FMath::RoundToDouble(Value), 1.0e-4));
	}

	return true;
}

// A formatter gets the exact values the mapper reaches, a fixed step on a discrete mapper included, and steps finer than
// the default text can show; fallback range ends that would read the same keep only one hash.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerFormatterValuesTest, "AudioWidgetToolkit.Ruler.FormatterValues", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerFormatterValuesTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;
	const auto MeasureSmall = [](const FString& InLabel) { return 10.0f; };

	TArray<double> FormattedValues;

	// Reachable values 1, 3, 5, 7, 9; a fixed step of 2 is anchored at 0, so its multiples are snapped onto them.
	const FAudioToolkitValueMapper Discrete = MakeRulerMapper(EAudioToolkitValueMapping::Linear, 1.0f, 9.0f, 2.0f);
	FAudioToolkitRulerTickParams DiscreteParams{
		.WidgetLength = 400.0f,
		.Step         = 2.0f,
		.MinSpacing   = 10.0f };
	DiscreteParams.LabelFormatter = [&FormattedValues](double InValue, int32 InDecimals)
	{
		FormattedValues.Add(InValue);
		return FString::Printf(TEXT("%.3f"), InValue);
	};

	const TArray<FAudioToolkitRulerTick> DiscreteTicks = BuildRulerTicks(Discrete, DiscreteParams, MeasureSmall);

	TestTrue(TEXT("Discrete has hashes"), DiscreteTicks.Num() > 0);
	TestTrue(TEXT("Formatter was called"), FormattedValues.Num() > 0);

	for (const double Value : FormattedValues)
	{
		const float Reachable = Discrete.GetValueForStepIndex(Discrete.GetStepIndex(static_cast<float>(Value)));

		TestEqual(FString::Printf(TEXT("Formatted %f is a value the mapper reaches"), Value), static_cast<float>(Value), Reachable);
	}

	// The default text counts kHz to 3 decimals, so it spaces values at least 1 Hz apart from 1000 Hz; a formatter is not
	// held to that.
	const FAudioToolkitRulerTickParams FineParams{
		.WidgetLength   = 1000.0f,
		.Step           = 0.1f,
		.MinSpacing     = 10.0f,
		.LabelFormatter = DiscreteParams.LabelFormatter };

	const TArray<FAudioToolkitRulerTick> FineTicks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Frequency, 1000.0f, 1000.9f), FineParams, MeasureSmall);

	TestTrue(TEXT("Formatter keeps sub-Hz steps from 1000 Hz"), FineTicks.Num() > 2);

	// A range narrower than the labels' 3 decimals: both ends would read "0.000", so only one is kept.
	const FAudioToolkitRulerTickParams NarrowParams{
		.WidgetLength = 100.0f,
		.Step         = 1.0f,
		.MinSpacing   = 10.0f };

	const TArray<FAudioToolkitRulerTick> NarrowTicks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0001f, 0.0002f), NarrowParams, MeasureSmall);

	TestEqual(TEXT("Range ends that read the same keep one hash"), NarrowTicks.Num(), 1);

	return true;
}

// A fixed step snapped onto a discrete grid labels with the grid's decimals, and auto spacing sized for wide end labels
// takes a finer step when the labels between them are narrower.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAudioToolkitRulerSnappedAndNarrowLabelsTest, "AudioWidgetToolkit.Ruler.SnappedAndNarrowLabels", AUDIO_TOOLKIT_RULER_TEST_FLAGS)
bool FAudioToolkitRulerSnappedAndNarrowLabelsTest::RunTest(const FString& InParameters)
{
	using namespace UE::Audio::WidgetToolkit;
	using namespace UE::Audio::WidgetToolkit::AudioToolkitRulerTestsPrivate;

	const FScopedEnglishCulture EnglishCulture;

	// Reachable values 0.05, 0.15 ... 0.95; the step of 0.2 has one decimal, the values it snaps to have two.
	const FAudioToolkitRulerTickParams SnappedParams{
		.WidgetLength = 400.0f,
		.Step         = 0.2f,
		.MinSpacing   = 10.0f };

	const TArray<FAudioToolkitRulerTick> SnappedTicks = BuildTestTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.05f, 0.95f, 0.1f), SnappedParams);

	TestTrue(TEXT("Snapped step has hashes"), SnappedTicks.Num() > 0);

	for (const FAudioToolkitRulerTick& Tick : SnappedTicks)
	{
		TestEqual(FString::Printf(TEXT("Label of %f shows the grid's decimals"), Tick.Value), Tick.Label, FString::Printf(TEXT("%.2f"), Tick.Value));
	}

	// End labels 80 wide size the first step at 1 (two hashes); a step of 0.5 fits too, as 0.5 is 10 wide and 50 from each end.
	const FAudioToolkitRulerTickParams NarrowParams{
		.WidgetLength = 100.0f,
		.MinSpacing   = 10.0f,
		.bShowLabels  = true };

	const auto MeasureWideEnds = [](const FString& InLabel)
	{
		const float Value = FCString::Atof(*InLabel);

		return Value == 0.0f || Value == 1.0f ? 80.0f : 10.0f;
	};

	const TArray<FAudioToolkitRulerTick> NarrowTicks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 0.0f, 1.0f), NarrowParams, MeasureWideEnds);

	TestEqual(TEXT("Finer step keeps three hashes"), NarrowTicks.Num(), 3);
	TestTrue(TEXT("Finer step keeps the middle"), ContainsValue(NarrowTicks, 0.5f));

	// The first step, 5, keeps the hash at 5; the finer step 2 has no value in 4.5..5.5, so the hash at 5 stays.
	const FAudioToolkitRulerTickParams MissParams{
		.WidgetLength = 6.0f,
		.MinSpacing   = 10.0f,
		.bShowLabels  = true };

	const TArray<FAudioToolkitRulerTick> MissTicks = BuildRulerTicks(MakeRulerMapper(EAudioToolkitValueMapping::Linear, 4.5f, 5.5f), MissParams, [](const FString& InLabel) { return 23.0f; });

	TestEqual(TEXT("A finer step that misses the range keeps the hash"), MissTicks.Num(), 1);
	TestTrue(TEXT("The kept hash is 5"), ContainsValue(MissTicks, 5.0f));

	return true;
}

#undef AUDIO_TOOLKIT_RULER_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
