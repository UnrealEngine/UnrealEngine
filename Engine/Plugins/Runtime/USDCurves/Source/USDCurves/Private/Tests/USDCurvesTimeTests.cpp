// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Math/NumericLimits.h"
#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesConversion.h"
#include "USDCurvesTime.h"
#include "USDCurvesTypes.h"
#include "USDMemory.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/usd/sdf/layer.h"
#include "USDIncludesEnd.h"

#include <string>
#endif // USE_USD_SDK

namespace UE::USDCurves::Tests::TimeTestsPrivate
{
	/** Seconds, most of them not exact in binary, and their whole ticks at 24000 ticks per second. */
	TArray<TPair<double, int32>> SecondsAndTicks()
	{
		return { { 0.0, 0 }, { 0.1, 2400 }, { 1.0 / 3.0, 8000 }, { 1.999, 47976 }, { 2.5, 60000 } };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTimeMappingTest,
	"Plugins.USDCurves.Time.Mapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTimeMappingTest::RunTest(const FString& Parameters)
{
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::TimeTestsPrivate;

	const FTimeMapping Ticks = TickMapping();
	TestTrue(TEXT("A third of a second is exactly tick 8000"), Time::KeyTimeCode(1.0 / 3.0, Ticks) == 8000.0);
	for (const double Seconds : { 0.0, 1.0 / 3.0, 2.5, -0.75 })
	{
		const double TimeCode = Time::KeyTimeCode(Seconds, Ticks);
		TestTrue(FString::Printf(TEXT("%g s is a whole tick (%.17g)"), Seconds, TimeCode), TimeCode == FMath::RoundToDouble(TimeCode));
		TestTrue(FString::Printf(TEXT("%g s comes back from tick %g"), Seconds, TimeCode), Time::TimeCodeToSeconds(TimeCode, Ticks) == Seconds);
	}

	const FTimeMapping Frames = FrameMapping();
	TestTrue(TEXT("Two seconds at 30 time codes per second from 100 is 160"), Time::KeyTimeCode(2.0, Frames) == 160.0);
	TestTrue(TEXT("Time code 160 is two seconds"), Time::TimeCodeToSeconds(160.0, Frames) == 2.0);
	TestTrue(TEXT("Time code 160 is tick 48000"), Time::TimeCodeToTicks(160.0, Frames) == 48000.0);

	TestTrue(TEXT("Half a second before second 0 at 24 is -12"), Time::KeyTimeCode(-0.5, MakeMapping(24.0, 0.0)) == -12.0);

	const FTimeMapping Negative = MakeMapping(30.0, -60.0);
	for (const double Seconds : { 0.0, 0.5, 1.0, 1.5 })
	{
		const double TimeCode = Time::KeyTimeCode(Seconds, Negative);
		TestTrue(FString::Printf(TEXT("%g s is a negative time code (%g)"), Seconds, TimeCode), TimeCode < 0.0);
		TestTrue(FString::Printf(TEXT("%g s comes back from time code %g"), Seconds, TimeCode), Time::TimeCodeToSeconds(TimeCode, Negative) == Seconds);
	}

	// Each key's whole tick, and the tick's seconds back as the closest double
	const FTimeMapping At24 = MakeMapping(24.0, 0.0);
	for (const TPair<double, int32>& Value : SecondsAndTicks())
	{
		TestEqual(FString::Printf(TEXT("%.17g s is tick %d"), Value.Key, Value.Value), SecondsToTick(Value.Key, At24).Value, Value.Value);
		TestTrue(FString::Printf(TEXT("Tick %d is %.17g s"), Value.Value, Value.Key), TickToSeconds(FFrameNumber(Value.Value), At24) == Value.Key);
		TestTrue(FString::Printf(TEXT("%.17g s at 24 time codes per second rounds back to tick %d"), Value.Key, Value.Value),
			Time::TimeCodeToTicks(Time::KeyTimeCode(Value.Key, At24), At24) == static_cast<double>(Value.Value));
	}
	TestTrue(TEXT("1.999 s doesn't come back from its time code at 24 time codes per second"), Time::TimeCodeToSeconds(Time::KeyTimeCode(1.999, At24), At24) != 1.999);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTimecodeStringsTest,
	"Plugins.USDCurves.Timecode.Strings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTimecodeStringsTest::RunTest(const FString& Parameters)
{
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;

	TestEqual(TEXT("A timecode"), Time::FormatTimecode(MakeTimecode(1, 2, 3, 4, false)), FString(TEXT("01:02:03:04")));
	TestEqual(TEXT("A drop frame timecode"), Time::FormatTimecode(MakeTimecode(1, 2, 3, 4, true)), FString(TEXT("01:02:03;04")));
	TestEqual(TEXT("A subframe"), Time::FormatTimecode(MakeTimecode(1, 2, 3, 4, false, 0.5f)), FString(TEXT("01:02:03:04.5")));
	TestEqual(TEXT("More than 99 hours"), Time::FormatTimecode(MakeTimecode(123, 0, 0, 29, false)), FString(TEXT("123:00:00:29")));
	TestEqual(TEXT("A small subframe"), Time::FormatTimecode(MakeTimecode(1, 2, 3, 4, false, 0.0001f)), FString(TEXT("01:02:03:04.0001")));
	const FTimecode BeforeZero = FTimecode::FromFrameNumber(FFrameNumber(-29), FFrameRate(24, 1), false);
	TestEqual(TEXT("A timecode before zero"), Time::FormatTimecode(BeforeZero), FString(TEXT("-00:00:01:05")));

	for (const FTimecode& Timecode : { MakeTimecode(1, 2, 3, 4, false), MakeTimecode(1, 2, 3, 4, true), MakeTimecode(1, 2, 3, 4, false, 0.5f),
		MakeTimecode(123, 0, 0, 29, false), MakeTimecode(0, 0, 10, 12, true, 1.0f / 3.0f), BeforeZero, MakeTimecode(-1, -2, -3, -4, true, 0.25f),
		MakeTimecode(0, 0, 1, 2, false, 1.2345679e-7f), MakeTimecode(0, 0, 1, 2, false, 1.0e-20f), MakeTimecode(0, 0, 1, 2, false, TNumericLimits<float>::Min()) })
	{
		const FString Text = Time::FormatTimecode(Timecode);
		FTimecode Read;
		TestTrue(FString::Printf(TEXT("%s reads back as the same timecode"), *Text),
			Time::ParseTimecode(Text, Read) && Read == Timecode && Read.bDropFrameFormat == Timecode.bDropFrameFormat);
	}

	FTimecode Ignored;
	for (const TCHAR* Bad : { TEXT("01:-2:03:04"), TEXT("--01:02:03:04"), TEXT("1:2:3"), TEXT("aa:bb:cc:dd"), TEXT("01:02:03:04."), TEXT("01;02:03:04") })
	{
		TestFalse(FString::Printf(TEXT("'%s' isn't a timecode"), Bad), Time::ParseTimecode(Bad, Ignored));
	}

	TestEqual(TEXT("An NTSC rate"), Time::FormatRate(FFrameRate(30000, 1001)), FString(TEXT("30000/1001")));
	FFrameRate Rate;
	TestTrue(TEXT("24/1 reads back"), Time::ParseRate(TEXT("24/1"), Rate) && Rate == FFrameRate(24, 1));
	for (const TCHAR* Bad : { TEXT("0/1"), TEXT("24"), TEXT("24/0"), TEXT("-24/1") })
	{
		TestFalse(FString::Printf(TEXT("'%s' isn't a rate"), Bad), Time::ParseRate(Bad, Rate));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTimeSecondsTest,
	"Plugins.USDCurves.Time.Seconds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTimeSecondsTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::TimeTestsPrivate;

	FCurve Curve;
	Curve.Name = TEXT("Seconds");
	Curve.ValueType = ECurveValueType::Double;
	FDiscreteCurve Discrete;
	Discrete.Name = TEXT("DiscreteSeconds");
	Discrete.ValueType = EDiscreteValueType::Int;
	for (const TPair<double, int32>& Value : SecondsAndTicks())
	{
		Curve.Keys.Add(MakeKey(Value.Key, static_cast<double>(Value.Value), RCIM_Linear));
		Discrete.Times.Add(Value.Key);
		Discrete.IntValues.Add(Value.Value);
	}

	// Seconds come back exactly, with their ticks, whatever the time base
	const TArray<TPair<const TCHAR*, FTimeMapping>> Mappings = { { TEXT("ticks"), TickMapping() }, { TEXT("24 time codes per second"), MakeMapping(24.0, 0.0) },
		{ TEXT("frames from 100"), FrameMapping() } };
	for (const TPair<const TCHAR*, FTimeMapping>& Mapping : Mappings)
	{
		for (const TCHAR* Through : { TEXT("memory"), TEXT(".usda"), TEXT(".usdc") })
		{
			const FString What = FString::Printf(TEXT("at %s through %s"), Mapping.Key, Through);
			FCurve Read;
			FDiscreteCurve DiscreteRead;
			FString Error;
			FString DiscreteError;
			bool bRead = false;
			bool bDiscreteRead = false;
			{
				FScopedUsdAllocs UsdAllocs;
				const bool bMemory = FCString::Strcmp(Through, TEXT("memory")) == 0;
				const FCurveAttributeData Written = CurveToUsd(Curve, Mapping.Value, SequencerRules());
				bRead = UsdToCurve(bMemory ? Written : ThroughFile(Written, Through), Mapping.Value, Read, Error);
				const FCurveAttributeData DiscreteWritten = DiscreteCurveToUsd(Discrete, Mapping.Value);
				bDiscreteRead = UsdToDiscreteCurve(bMemory ? DiscreteWritten : ThroughFile(DiscreteWritten, Through), Mapping.Value, DiscreteRead, DiscreteError);
			}
			if (TestTrue(FString::Printf(TEXT("The curve %s reads back"), *What), bRead))
			{
				TestCurvesEqual(*this, FString::Printf(TEXT("The curve %s keeps its seconds"), *What), Curve, Read);
				for (int32 Index = 0; Index < Read.Keys.Num() && Index < SecondsAndTicks().Num(); ++Index)
				{
					TestEqual(FString::Printf(TEXT("Key %d %s is at its tick"), Index, *What), SecondsToTick(Read.Keys[Index].Time, Mapping.Value).Value,
						SecondsAndTicks()[Index].Value);
				}
			}
			else
			{
				AddInfo(Error);
			}
			if (TestTrue(FString::Printf(TEXT("The discrete curve %s reads back"), *What), bDiscreteRead))
			{
				TestDiscreteCurvesEqual(*this, FString::Printf(TEXT("The discrete curve %s keeps its seconds"), *What), Discrete, DiscreteRead);
			}
			else
			{
				AddInfo(DiscreteError);
			}
		}
	}

	// At the tick resolution, knot times are the whole ticks
	bool bWholeTicks = false;
	{
		FScopedUsdAllocs UsdAllocs;
		const pxr::TsKnotMap Knots = CurveToUsd(Curve, TickMapping(), SequencerRules()).Spline.GetKnots();
		bWholeTicks = static_cast<int32>(Knots.size()) == SecondsAndTicks().Num();
		int32 Index = 0;
		for (const pxr::TsKnot& Knot : Knots)
		{
			bWholeTicks = bWholeTicks && Knot.GetTime() == static_cast<double>(SecondsAndTicks()[Index++].Value);
		}
	}
	TestTrue(TEXT("At the tick resolution, knot times are the keys' whole ticks"), bWholeTicks);

	// A knot another tool moved takes its seconds and its tick from its time code
	const FTimeMapping At24 = MakeMapping(24.0, 0.0);
	bool bMovedRead = false;
	FCurve MovedRead;
	FString MovedError;
	{
		FScopedUsdAllocs UsdAllocs;
		FCurveAttributeData Data = CurveToUsd(Curve, At24, SequencerRules());
		const double OldTime = Time::KeyTimeCode(1.999, At24);
		pxr::TsKnot Moved;
		for (const pxr::TsKnot& Knot : Data.Spline.GetKnots())
		{
			if (Knot.GetTime() == OldTime)
			{
				Moved = Knot;
			}
		}
		Data.Spline.RemoveKnot(OldTime);
		Moved.SetTime(48.0);
		Data.Spline.SetKnot(Moved);
		bMovedRead = UsdToCurve(Data, At24, MovedRead, MovedError);
	}
	if (TestTrue(TEXT("The curve with a moved knot reads back"), bMovedRead)
		&& TestEqual(TEXT("The curve with a moved knot keeps its keys"), MovedRead.Keys.Num(), Curve.Keys.Num()))
	{
		TestTrue(TEXT("The moved knot is at the seconds of its time code"), MovedRead.Keys[3].Time == 2.0);
		TestEqual(TEXT("The moved knot is at the tick of its time code"), SecondsToTick(MovedRead.Keys[3].Time, At24).Value, 48000);
		TestTrue(TEXT("The other knots keep their stored seconds"), MovedRead.Keys[1].Time == 0.1 && MovedRead.Keys[4].Time == 2.5);
	}
	else
	{
		AddInfo(MovedError);
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTimeHeaderTest,
	"Plugins.USDCurves.Time.Header",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTimeHeaderTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;

	FTimeMapping Written;
	Written.TimeCodesPerSecond = 30.0;
	Written.TimeCodeAtSecondZero = 100.0;
	Written.TickResolution = FFrameRate(60000, 1);
	Written.DisplayRate = FFrameRate(30000, 1001);
	FTimeMapping Read;
	FTimeMapping ReadText;
	FTimeMapping Unread;
	bool bRead = false;
	bool bReadText = false;
	bool bReadEmpty = true;
	double FramesPerSecond = 0.0;
	FString Error;
	FString EmptyError;
	{
		FScopedUsdAllocs UsdAllocs;
		const pxr::SdfLayerRefPtr Layer = pxr::SdfLayer::CreateAnonymous("header.usda");
		WriteTimeHeader(Layer, Written);
		FramesPerSecond = Layer->GetFramesPerSecond();
		bRead = ReadTimeHeader(Layer, Read, Error);

		std::string Text;
		Layer->ExportToString(&Text);
		const pxr::SdfLayerRefPtr Copy = pxr::SdfLayer::CreateAnonymous("copy.usda");
		bReadText = Copy->ImportFromString(Text) && ReadTimeHeader(Copy, ReadText, Error);

		bReadEmpty = ReadTimeHeader(pxr::SdfLayer::CreateAnonymous("empty.usda"), Unread, EmptyError);
	}
	const auto IsSameMapping = [](const FTimeMapping& A, const FTimeMapping& B)
	{
		return A.TimeCodesPerSecond == B.TimeCodesPerSecond && A.TimeCodeAtSecondZero == B.TimeCodeAtSecondZero && A.TickResolution == B.TickResolution
			&& A.DisplayRate == B.DisplayRate;
	};
	TestTrue(FString::Printf(TEXT("The time header reads back (%s)"), *Error), bRead && IsSameMapping(Written, Read));
	TestTrue(TEXT("The time header reads back through .usda text"), bReadText && IsSameMapping(Written, ReadText));
	TestTrue(TEXT("framesPerSecond is the display rate"), FramesPerSecond == FFrameRate(30000, 1001).AsDecimal());
	TestFalse(TEXT("A layer without a time header doesn't read"), bReadEmpty);
	TestTrue(FString::Printf(TEXT("The error says so (%s)"), *EmptyError), EmptyError.Contains(TEXT("no curve time header")));
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
