// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesConversion.h"
#include "USDMemory.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/gf/half.h"
#include "pxr/base/tf/token.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/ts/typeHelpers.h"
#include "pxr/base/ts/types.h"
#include "USDIncludesEnd.h"

namespace UE::USDCurves::Tests::ForeignTestsPrivate
{
	/** 24 time codes per second; second 0 at time code 0. */
	FTimeMapping FrameRate24()
	{
		return MakeMapping(24.0, 0.0);
	}

	template<typename ValueType>
	pxr::TsKnot MakeKnot(double TimeCode, double Value, pxr::TsInterpMode NextInterpolation, double PreSlope, double PostSlope, double PreWidth, double PostWidth)
	{
		pxr::TsTypedKnot<ValueType> Knot;
		Knot.SetTime(TimeCode);
		Knot.SetValue(static_cast<ValueType>(Value));
		Knot.SetNextInterpolation(NextInterpolation);
		Knot.SetPreTanSlope(static_cast<ValueType>(PreSlope));
		Knot.SetPostTanSlope(static_cast<ValueType>(PostSlope));
		Knot.SetPreTanWidth(PreWidth);
		Knot.SetPostTanWidth(PostWidth);
		return Knot;
	}

	/** Knots at 0, 24 and 48: one arrive side 12 wide (weighted), the others a third of their segments; the middle knot's slopes differ. */
	template<typename ValueType>
	pxr::TsSpline MakeThreeKnotSpline(pxr::TsCurveType CurveType)
	{
		pxr::TsSpline Spline(pxr::Ts_GetType<ValueType>());
		Spline.SetCurveType(CurveType);
		pxr::TsKnotMap Knots;
		Knots.insert(MakeKnot<ValueType>(0.0, 0.0, pxr::TsInterpCurve, 0.5, 0.5, 0.0, 8.0));
		Knots.insert(MakeKnot<ValueType>(24.0, 1.0, pxr::TsInterpCurve, 0.5, 0.25, 12.0, 8.0));
		Knots.insert(MakeKnot<ValueType>(48.0, 0.0, pxr::TsInterpCurve, 0.0, 0.0, 8.0, 0.0));
		Spline.SetKnots(Knots);
		return Spline;
	}

	/** The curve MakeThreeKnotSpline reads as, at 24 time codes per second. */
	FCurve ExpectedThreeKnotCurve(bool bHermite)
	{
		FCurve Curve;
		Curve.ValueType = ECurveValueType::Double;
		Curve.Keys = {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 0.5 * 24.0, 0.5 * 24.0),
			MakeKey(1.0, 1.0, RCIM_Cubic, RCTM_Break, 0.5 * 24.0, 0.25 * 24.0),
			MakeKey(2.0, 0.0, RCIM_Cubic, RCTM_User, 0.0, 0.0) };
		if (!bHermite)
		{
			Curve.Keys[1].WeightMode = RCTWM_WeightedArrive;
			Curve.Keys[1].ArriveWeight = 12.0 / (24.0 * FMath::Cos(FMath::Atan(0.5 * 24.0)));
		}
		return Curve;
	}

	FCurveAttributeData MakeForeignData(const pxr::SdfValueTypeName& ValueType, const pxr::TsSpline& Spline)
	{
		FCurveAttributeData Data;
		Data.ValueType = ValueType;
		Data.Spline = Spline;
		return Data;
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesForeignReadTest,
	"Plugins.USDCurves.Foreign.Read",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesForeignReadTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::ForeignTestsPrivate;

	const auto Read = [this](const TCHAR* What, const FCurveAttributeData& Data, FCurve& OutCurve)
	{
		FString Error;
		const bool bRead = UsdToCurve(Data, FrameRate24(), OutCurve, Error);
		if (!TestTrue(FString::Printf(TEXT("%s reads"), What), bRead))
		{
			AddInfo(Error);
		}
		return bRead;
	};

	FScopedUsdAllocs UsdAllocs;
	FCurve Curve;

	// Bezier: a side is weighted when its width isn't a third of its segment; a knot whose slopes differ is Break
	if (Read(TEXT("A Bezier spline"), MakeForeignData(pxr::SdfValueTypeNames->Double, MakeThreeKnotSpline<double>(pxr::TsCurveTypeBezier)), Curve))
	{
		TestCurvesEqual(*this, TEXT("A Bezier spline from another tool"), ExpectedThreeKnotCurve(false), Curve);
	}

	// Hermite: every side is unweighted
	if (Read(TEXT("A Hermite spline"), MakeForeignData(pxr::SdfValueTypeNames->Double, MakeThreeKnotSpline<double>(pxr::TsCurveTypeHermite)), Curve))
	{
		TestCurvesEqual(*this, TEXT("A Hermite spline from another tool"), ExpectedThreeKnotCurve(true), Curve);
	}

	// An inner loop reads as its baked knots
	{
		pxr::TsSpline Looped(pxr::Ts_GetType<double>());
		pxr::TsKnotMap Knots;
		Knots.insert(MakeKnot<double>(0.0, 0.0, pxr::TsInterpLinear, 0.0, 0.0, 0.0, 0.0));
		Knots.insert(MakeKnot<double>(12.0, 1.0, pxr::TsInterpLinear, 0.0, 0.0, 0.0, 0.0));
		Knots.insert(MakeKnot<double>(24.0, 0.0, pxr::TsInterpLinear, 0.0, 0.0, 0.0, 0.0));
		Looped.SetKnots(Knots);
		pxr::TsLoopParams Loop;
		Loop.protoStart = 0.0;
		Loop.protoEnd = 24.0;
		Loop.numPreLoops = 1;
		Loop.numPostLoops = 1;
		Looped.SetInnerLoopParams(Loop);
		const pxr::TsKnotMap Baked = Looped.GetKnotsWithInnerLoopsBaked();
		TestTrue(TEXT("Baking the inner loop adds knots"), Baked.size() > Knots.size());
		if (Read(TEXT("A spline with an inner loop"), MakeForeignData(pxr::SdfValueTypeNames->Double, Looped), Curve)
			&& TestEqual(TEXT("An inner loop reads as its baked knots"), Curve.Keys.Num(), static_cast<int32>(Baked.size())))
		{
			int32 Index = 0;
			for (const pxr::TsKnot& Knot : Baked)
			{
				double Value = 0.0;
				Knot.GetValue(&Value);
				TestTrue(FString::Printf(TEXT("Baked knot %d"), Index), Curve.Keys[Index].Time == Knot.GetTime() / 24.0 && Curve.Keys[Index].Value == Value);
				++Index;
			}
		}
	}

	// A half spline reads as a float curve
	if (Read(TEXT("A half spline"), MakeForeignData(pxr::SdfValueTypeNames->Half, MakeThreeKnotSpline<pxr::GfHalf>(pxr::TsCurveTypeBezier)), Curve))
	{
		TestTrue(TEXT("A half spline reads as a float curve"), Curve.ValueType == ECurveValueType::Float && Curve.Keys.Num() == 3);
	}

	// Float time samples read as Linear keys, or Constant keys when the stage holds them
	for (const bool bHeld : { false, true })
	{
		FCurveAttributeData Data;
		Data.ValueType = pxr::SdfValueTypeNames->Float;
		Data.TimeSamples[0.0] = pxr::VtValue(1.0f);
		Data.TimeSamples[12.0] = pxr::VtValue(3.0f);
		Data.bHeldTimeSamples = bHeld;
		FCurve Expected;
		Expected.Keys = { MakeKey(0.0, 1.0, bHeld ? RCIM_Constant : RCIM_Linear), MakeKey(0.5, 3.0, bHeld ? RCIM_Constant : RCIM_Linear) };
		if (Read(bHeld ? TEXT("Held float time samples") : TEXT("Float time samples"), Data, Curve))
		{
			TestCurvesEqual(*this, bHeld ? TEXT("Held float time samples read as Constant keys") : TEXT("Float time samples read as Linear keys"), Expected, Curve);
		}
	}

	// Sloped post-extrapolation reads as Linear
	{
		pxr::TsSpline Sloped = MakeThreeKnotSpline<double>(pxr::TsCurveTypeBezier);
		Sloped.SetPostExtrapolation(pxr::TsExtrapolation(pxr::TsExtrapSloped, 2.0));
		if (Read(TEXT("A spline with sloped post-extrapolation"), MakeForeignData(pxr::SdfValueTypeNames->Double, Sloped), Curve))
		{
			TestTrue(TEXT("Sloped post-extrapolation reads as Linear"), Curve.PostInfinity == RCCE_Linear);
		}
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesForeignRejectedTest,
	"Plugins.USDCurves.Foreign.Rejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesForeignRejectedTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::ForeignTestsPrivate;

	FScopedUsdAllocs UsdAllocs;
	const auto CheckRejected = [this](const TCHAR* What, const pxr::TsSpline& Spline, const TCHAR* Feature)
	{
		FCurve Curve;
		FString Error;
		TestFalse(FString::Printf(TEXT("%s isn't read"), What), UsdToCurve(MakeForeignData(pxr::SdfValueTypeNames->Double, Spline), FrameRate24(), Curve, Error));
		TestTrue(FString::Printf(TEXT("%s: the error names it (%s)"), What, *Error), Error.Contains(Feature));
	};

	pxr::TsSpline ValueBlock = MakeThreeKnotSpline<double>(pxr::TsCurveTypeBezier);
	pxr::TsKnot Blocked = MakeKnot<double>(0.0, 0.0, pxr::TsInterpValueBlock, 0.0, 0.0, 0.0, 0.0);
	ValueBlock.SetKnot(Blocked);
	CheckRejected(TEXT("A spline with a value block"), ValueBlock, TEXT("value block"));

	pxr::TsSpline DualValued = MakeThreeKnotSpline<double>(pxr::TsCurveTypeBezier);
	pxr::TsKnot Dual = MakeKnot<double>(24.0, 1.0, pxr::TsInterpCurve, 0.5, 0.25, 12.0, 8.0);
	Dual.SetPreValue(0.5);
	DualValued.SetKnot(Dual);
	CheckRejected(TEXT("A spline with a dual-valued knot"), DualValued, TEXT("dual-valued"));

	pxr::TsSpline AutoEase = MakeThreeKnotSpline<double>(pxr::TsCurveTypeBezier);
	pxr::TsKnot Eased = MakeKnot<double>(24.0, 1.0, pxr::TsInterpCurve, 0.5, 0.25, 12.0, 8.0);
	Eased.SetPostTanAlgorithm(pxr::TsTangentAlgorithmAutoEase);
	AutoEase.SetKnot(Eased);
	CheckRejected(TEXT("A spline with an AutoEase knot"), AutoEase, TEXT("AutoEase"));
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesForeignEditedTest,
	"Plugins.USDCurves.Foreign.Edited",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesForeignEditedTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::ForeignTestsPrivate;

	FScopedUsdAllocs UsdAllocs;
	FCurve Curve;
	Curve.Name = TEXT("Edited");
	Curve.ValueType = ECurveValueType::Double;
	Curve.Keys = {
		MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_Auto, 1.0, 1.0, RCTWM_WeightedArrive, 1.7, 0.0),
		MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_Auto, 1.0, 1.0) };
	FCurveAttributeData Data = CurveToUsd(Curve, TickMapping(), SequencerRules());

	// Another tool moves the weighted knot and adds one with handles that aren't a third of its segment
	pxr::TsKnot Moved;
	for (const pxr::TsKnot& Knot : Data.Spline.GetKnots())
	{
		if (Knot.GetTime() == 0.0)
		{
			Moved = Knot;
		}
	}
	Moved.SetValue(5.0);
	Data.Spline.SetKnot(Moved);
	Data.Spline.SetKnot(MakeKnot<double>(24000.0, 2.0, pxr::TsInterpCurve, 0.0, 0.0, 1000.0, 0.0));

	FCurve Read;
	FString Error;
	if (!TestTrue(TEXT("The edited curve reads"), UsdToCurve(Data, TickMapping(), Read, Error)) || !TestEqual(TEXT("The edited curve has three keys"), Read.Keys.Num(), 3))
	{
		AddInfo(Error);
		return true;
	}
	TestTrue(TEXT("The moved knot's value is the other tool's"), Read.Keys[0].Value == 5.0);
	TestTrue(TEXT("The moved knot keeps its stored weight"), Read.Keys[0].WeightMode == RCTWM_WeightedArrive && Read.Keys[0].ArriveWeight == 1.7);
	TestTrue(TEXT("The added knot reads unweighted"), Read.Keys[2].WeightMode == RCTWM_WeightedNone);
	TestTrue(TEXT("The added knot takes the curve's default tangent mode"), Read.Keys[2].TangentMode == RCTM_Auto);

	// Another tool replaces the spline with time samples: they read as its keys, with the curve's name and stored seconds
	{
		FCurveAttributeData Sampled = CurveToUsd(Curve, TickMapping(), SequencerRules());
		Sampled.Spline = pxr::TsSpline();
		Sampled.TimeSamples[0.0] = pxr::VtValue(3.0);
		Sampled.TimeSamples[12000.0] = pxr::VtValue(4.0);
		FCurve SampledRead;
		FString SampledError;
		if (TestTrue(TEXT("A curve the plugin wrote, in time samples, reads"), UsdToCurve(Sampled, TickMapping(), SampledRead, SampledError))
			&& TestEqual(TEXT("The time samples read as keys"), SampledRead.Keys.Num(), 2))
		{
			TestEqual(TEXT("The sampled curve keeps its name"), SampledRead.Name, Curve.Name);
			TestTrue(TEXT("The samples read as Linear keys at their seconds"), SampledRead.Keys[1].Time == 0.5 && SampledRead.Keys[1].Value == 4.0
				&& SampledRead.Keys[1].InterpMode == RCIM_Linear);
		}
		else
		{
			AddInfo(SampledError);
		}
	}

	// Another tool adds a dual-valued knot or an inner loop: the curve is rejected as another tool's would be, or its loop is baked
	{
		FCurveAttributeData Dual = CurveToUsd(Curve, TickMapping(), SequencerRules());
		pxr::TsKnot DualKnot = MakeKnot<double>(24000.0, 2.0, pxr::TsInterpCurve, 0.0, 0.0, 8000.0, 0.0);
		DualKnot.SetPreValue(1.0);
		Dual.Spline.SetKnot(DualKnot);
		FCurve DualRead;
		FString DualError;
		TestFalse(TEXT("A curve the plugin wrote with a dual-valued knot isn't read"), UsdToCurve(Dual, TickMapping(), DualRead, DualError));
		TestTrue(FString::Printf(TEXT("The error names the dual-valued knot (%s)"), *DualError), DualError.Contains(TEXT("dual-valued")));

		FCurveAttributeData Looped = CurveToUsd(Curve, TickMapping(), SequencerRules());
		pxr::TsLoopParams Loop;
		Loop.protoStart = 0.0;
		Loop.protoEnd = 12000.0;
		Loop.numPostLoops = 1;
		Looped.Spline.SetInnerLoopParams(Loop);
		const int32 NumBaked = static_cast<int32>(Looped.Spline.GetKnotsWithInnerLoopsBaked().size());
		FCurve LoopedRead;
		FString LoopedError;
		if (TestTrue(TEXT("A curve the plugin wrote with an inner loop reads"), UsdToCurve(Looped, TickMapping(), LoopedRead, LoopedError)))
		{
			TestTrue(TEXT("Baking the inner loop adds knots"), NumBaked > Curve.Keys.Num());
			TestEqual(TEXT("The inner loop reads as its baked knots"), LoopedRead.Keys.Num(), NumBaked);
		}
		else
		{
			AddInfo(LoopedError);
		}
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesForeignDiscreteTest,
	"Plugins.USDCurves.Foreign.Discrete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesForeignDiscreteTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::ForeignTestsPrivate;

	FScopedUsdAllocs UsdAllocs;
	FCurveAttributeData Enum;
	Enum.ValueType = pxr::SdfValueTypeNames->UChar;
	Enum.TimeSamples[0.0] = pxr::VtValue(static_cast<unsigned char>(3));
	FDiscreteCurve Curve;
	FString Error;
	if (TestTrue(TEXT("uchar samples from another tool read"), UsdToDiscreteCurve(Enum, FrameRate24(), Curve, Error)))
	{
		TestTrue(TEXT("uchar samples read as an Enum curve without an enum path"), Curve.ValueType == EDiscreteValueType::Enum && Curve.EnumPath.IsEmpty()
			&& Curve.IntValues == TArray<int32>({ 3 }));
	}

	FCurveAttributeData Token;
	Token.ValueType = pxr::SdfValueTypeNames->Token;
	Token.TimeSamples[12.0] = pxr::VtValue(pxr::TfToken("Walk"));
	if (TestTrue(TEXT("Token samples from another tool read"), UsdToDiscreteCurve(Token, FrameRate24(), Curve, Error)))
	{
		TestTrue(TEXT("Token samples read as a Name curve"), Curve.ValueType == EDiscreteValueType::Name && Curve.NameValues == TArray<FName>({ FName(TEXT("Walk")) })
			&& Curve.Times == TArray<double>({ 0.5 }));
	}
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
