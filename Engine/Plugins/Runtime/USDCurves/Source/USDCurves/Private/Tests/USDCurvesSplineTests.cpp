// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Math/RandomStream.h"
#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesConversion.h"
#include "USDCurvesKeys.h"
#include "USDMemory.h"

#if USE_USD_SDK
#include "USDIncludesStart.h"
#include "pxr/base/ts/knot.h"
#include "pxr/base/ts/knotMap.h"
#include "pxr/base/ts/types.h"
#include "USDIncludesEnd.h"

#include <string>

namespace UE::USDCurves::Tests::SplineTestsPrivate
{
	/** The curve after CurveToUsd and UsdToCurve; false with an error when it doesn't read back. Opens its own FScopedUsdAllocs scope. */
	bool RoundTrip(const FCurve& Curve, const FTimeMapping& Mapping, const FShapeRules& Rules, FCurve& OutCurve, FString& OutError)
	{
		FScopedUsdAllocs UsdAllocs;
		const FCurveAttributeData Data = CurveToUsd(Curve, Mapping, Rules);
		return UsdToCurve(Data, Mapping, OutCurve, OutError);
	}

	bool FindKnot(const pxr::TsKnotMap& Knots, double TimeCode, pxr::TsKnot& OutKnot)
	{
		for (const pxr::TsKnot& Knot : Knots)
		{
			if (Knot.GetTime() == TimeCode)
			{
				OutKnot = Knot;
				return true;
			}
		}
		return false;
	}

	bool HasKnotKey(const pxr::TsKnot& Knot, const char* KeyPath)
	{
		const pxr::VtDictionary KnotData = Knot.GetCustomData();
		return KnotData.GetValueAtPath(KeyPath) != nullptr;
	}

	bool HasKnotString(const pxr::TsKnot& Knot, const char* KeyPath, const char* Expected)
	{
		const pxr::VtDictionary KnotData = Knot.GetCustomData();
		const pxr::VtValue* Value = KnotData.GetValueAtPath(KeyPath);
		return Value && Value->IsHolding<std::string>() && Value->UncheckedGet<std::string>() == Expected;
	}

	/** Whether any knot stores a tangent or a weight. */
	bool StoresTangentsOrWeights(const pxr::TsSpline& Spline)
	{
		for (const pxr::TsKnot& Knot : Spline.GetKnots())
		{
			if (HasKnotKey(Knot, Keys::ArriveTangent) || HasKnotKey(Knot, Keys::LeaveTangent) || HasKnotKey(Knot, Keys::ArriveWeight) || HasKnotKey(Knot, Keys::LeaveWeight))
			{
				return true;
			}
		}
		return false;
	}

	const FCurve& FindCase(const TArray<FMappedCase>& Cases, const TCHAR* Name)
	{
		return Cases.FindByPredicate([Name](const FMappedCase& Case)
		{
			return Case.Name == Name;
		})->Curve;
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesRoundTripTest,
	"Plugins.USDCurves.Splines.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesRoundTripTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::SplineTestsPrivate;

	const TArray<TPair<const TCHAR*, FShapeRules>> RuleSets = { { TEXT("Sequencer rules"), SequencerRules() }, { TEXT("FRichCurve rules"), FShapeRules::RichCurve() } };
	const TArray<TPair<const TCHAR*, FTimeMapping>> Mappings = { { TEXT("ticks"), TickMapping() }, { TEXT("frames from 100"), FrameMapping() } };
	for (const FCase& Case : MakeRoundTripCases())
	{
		for (int32 MappingIndex = 0; MappingIndex < Mappings.Num(); ++MappingIndex)
		{
			for (const TPair<const TCHAR*, FShapeRules>& Rules : RuleSets)
			{
				for (const ECurveValueType Type : { ECurveValueType::Float, ECurveValueType::Double })
				{
					FCurve Curve = Case.Curve;
					Curve.ValueType = Type;
					if (Type == ECurveValueType::Float)
					{
						Curve = RoundedToFloat(Curve);
					}
					if (Curve.Timecode.IsSet() && MappingIndex == 1)
					{
						// Between two frames at 30 time codes per second
						Curve.Timecode->Seconds = 0.53125;
					}
					const FString What = FString::Printf(TEXT("%s (%s, %s, %s)"), *Case.Name, Type == ECurveValueType::Float ? TEXT("float") : TEXT("double"),
						Mappings[MappingIndex].Key, Rules.Key);
					FCurve Read;
					FString Error;
					if (TestTrue(What + TEXT(" reads back"), RoundTrip(Curve, Mappings[MappingIndex].Value, Rules.Value, Read, Error)))
					{
						TestCurvesEqual(*this, What + TEXT(" comes back identically"), Curve, Read);
					}
					else
					{
						AddInfo(Error);
					}
				}
			}
		}
	}

	// The Linear key before a Cubic key and the None key, under each rule set
	{
		FScopedUsdAllocs UsdAllocs;
		const FCurve Interpolations = MakeRoundTripCases()[0].Curve;
		for (const bool bSequencer : { true, false })
		{
			const FCurveAttributeData Data = CurveToUsd(Interpolations, TickMapping(), bSequencer ? SequencerRules() : FShapeRules::RichCurve());
			const pxr::TsKnotMap Knots = Data.Spline.GetKnots();
			pxr::TsKnot LinearKnot;
			pxr::TsKnot NoneKnot;
			if (!TestTrue(TEXT("The Linear and None keys have knots"), FindKnot(Knots, 12000.0, LinearKnot) && FindKnot(Knots, 24000.0, NoneKnot)))
			{
				continue;
			}
			const TCHAR* Rules = bSequencer ? TEXT("Sequencer rules") : TEXT("FRichCurve rules");
			if (bSequencer)
			{
				TestTrue(FString::Printf(TEXT("%s: a Linear key before a Cubic key is a curve knot marked Linear"), Rules),
					LinearKnot.GetNextInterpolation() == pxr::TsInterpCurve && HasKnotString(LinearKnot, Keys::InterpMode, "Linear"));
				TestTrue(FString::Printf(TEXT("%s: a None key is held"), Rules), NoneKnot.GetNextInterpolation() == pxr::TsInterpHeld);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: a Linear key before a Cubic key is a linear knot"), Rules),
					LinearKnot.GetNextInterpolation() == pxr::TsInterpLinear && !HasKnotKey(LinearKnot, Keys::InterpMode));
				TestTrue(FString::Printf(TEXT("%s: a None key is a curve knot"), Rules), NoneKnot.GetNextInterpolation() == pxr::TsInterpCurve);
			}
			TestTrue(FString::Printf(TEXT("%s: a None key is marked None"), Rules), HasKnotString(NoneKnot, Keys::InterpMode, "None"));
		}
	}

	// Linear extrapolation after a Cubic edge key: its tangent under the edge-key rule, else the slope through the two edge keys
	{
		FScopedUsdAllocs UsdAllocs;
		const TArray<FCase> Cases = MakeRoundTripCases();
		FCurve Linear = Cases.FindByPredicate([](const FCase& Case)
		{
			return Case.Name == TEXT("ExtrapolationLinear");
		})->Curve;
		Linear.ValueType = ECurveValueType::Double;
		const pxr::TsExtrapolation FromEdgeKey = CurveToUsd(Linear, TickMapping(), SequencerRules()).Spline.GetPostExtrapolation();
		const pxr::TsExtrapolation ThroughEdgeKeys = CurveToUsd(Linear, TickMapping(), FShapeRules::RichCurve()).Spline.GetPostExtrapolation();
		TestTrue(TEXT("Under the edge-key rule the post-extrapolation takes the edge key's tangent"),
			FromEdgeKey.mode == pxr::TsExtrapSloped && FMath::IsNearlyEqual(FromEdgeKey.slope, 3.0 / 24000.0, 1.e-15));
		TestTrue(TEXT("Under FRichCurve's rule the post-extrapolation takes the slope through the two edge keys"),
			ThroughEdgeKeys.mode == pxr::TsExtrapSloped && FMath::IsNearlyEqual(ThroughEdgeKeys.slope, (1.0 - 2.0) / 12000.0, 1.e-15));
	}

	// Of the keys at one time the last is kept
	{
		FCurve Curve;
		Curve.Name = TEXT("KeysAtOneTime");
		Curve.ValueType = ECurveValueType::Double;
		Curve.Keys = { MakeKey(0.0, 0.0), MakeKey(1.0, 1.0), MakeKey(1.0, 2.0), MakeKey(1.0, 3.0), MakeKey(2.0, 0.0) };
		FCurve Expected = Curve;
		Expected.Keys = { MakeKey(0.0, 0.0), MakeKey(1.0, 3.0), MakeKey(2.0, 0.0) };
		int32 NumSkippedKeys = 0;
		FCurve Read;
		FString Error;
		bool bRead = false;
		{
			FScopedUsdAllocs UsdAllocs;
			const FCurveAttributeData Data = CurveToUsd(Curve, TickMapping(), SequencerRules(), &NumSkippedKeys);
			bRead = UsdToCurve(Data, TickMapping(), Read, Error);
		}
		TestEqual(TEXT("Two of the keys at one time are skipped"), NumSkippedKeys, 2);
		if (TestTrue(TEXT("The curve with keys at one time reads back"), bRead))
		{
			TestCurvesEqual(*this, TEXT("The last of the keys at one time is kept"), Expected, Read);
		}
	}

	// Names compare case-sensitively
	{
		const FCurve Curve = MakeRoundTripCases()[0].Curve;
		FCurve Renamed = Curve;
		Renamed.Name = Curve.Name.ToUpper();
		TestFalse(TEXT("Curves whose names differ only in case aren't equal"), Curve == Renamed);
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesExactnessTest,
	"Plugins.USDCurves.Splines.Exactness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesExactnessTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::SplineTestsPrivate;

	const auto CheckNothingStored = [this](const TCHAR* What, const FCurve& Curve, const FTimeMapping& Mapping)
	{
		bool bStores = true;
		bool bRead = false;
		FCurve Read;
		FString Error;
		{
			FScopedUsdAllocs UsdAllocs;
			const FCurveAttributeData Data = CurveToUsd(Curve, Mapping, SequencerRules());
			bStores = StoresTangentsOrWeights(Data.Spline);
			bRead = UsdToCurve(Data, Mapping, Read, Error);
		}
		TestFalse(FString::Printf(TEXT("%s: no knot stores a tangent or a weight"), What), bStores);
		if (TestTrue(FString::Printf(TEXT("%s reads back"), What), bRead))
		{
			TestCurvesEqual(*this, FString::Printf(TEXT("%s comes back identically"), What), Curve, Read);
		}
	};

	FCurve FrameRate;
	FrameRate.Name = TEXT("FloatAtFrameRate");
	FrameRate.Keys = {
		MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 1.25, 1.25),
		MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_Break, static_cast<double>(-0.3f), 1.25),
		MakeKey(1.0, 0.0, RCIM_Cubic, RCTM_User, 1.25, 1.25) };
	CheckNothingStored(TEXT("A float curve at 30 time codes per second"), RoundedToFloat(FrameRate), MakeMapping(30.0, 0.0));

	FCurve Ticks;
	Ticks.Name = TEXT("FloatAtTicks");
	Ticks.Keys = { MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 36.0, 36.0), MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_User, 1.25, 1.25) };
	CheckNothingStored(TEXT("A float curve at the tick resolution"), RoundedToFloat(Ticks), TickMapping());

	// A double tangent is stored when the slope doesn't give it back, as 1.9 / 30 * 30 doesn't
	FCurve DoubleCurve;
	DoubleCurve.Name = TEXT("DoubleAtFrameRate");
	DoubleCurve.ValueType = ECurveValueType::Double;
	DoubleCurve.Keys = { MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, 1.9, 1.9), MakeKey(0.5, 1.0, RCIM_Cubic, RCTM_User, 1.9, 1.9) };
	const bool bExpectStored = (1.9 / 30.0) * 30.0 != 1.9;
	TestTrue(TEXT("1.9 doesn't come back from its slope at 30 time codes per second"), bExpectStored);
	bool bStored = !bExpectStored;
	bool bRead = false;
	FCurve Read;
	FString Error;
	{
		FScopedUsdAllocs UsdAllocs;
		const FCurveAttributeData Data = CurveToUsd(DoubleCurve, MakeMapping(30.0, 0.0), SequencerRules());
		pxr::TsKnot First;
		bStored = FindKnot(Data.Spline.GetKnots(), 0.0, First) && HasKnotKey(First, Keys::LeaveTangent);
		bRead = UsdToCurve(Data, MakeMapping(30.0, 0.0), Read, Error);
	}
	TestEqual(TEXT("A double tangent is stored exactly when the slope doesn't give it back"), bStored, bExpectStored);
	if (TestTrue(TEXT("The double curve reads back"), bRead))
	{
		TestCurvesEqual(*this, TEXT("The double curve comes back identically"), DoubleCurve, Read);
	}

	// Float tangents per tick converted to seconds, as Sequencer's are, come back exactly, from the slope or stored
	{
		const auto PerTick = [](float TangentPerTick)
		{
			return static_cast<double>(TangentPerTick) * 24000.0;
		};
		FCurve PerTickCurve;
		PerTickCurve.Name = TEXT("TangentsPerTick");
		PerTickCurve.Keys = {
			MakeKey(0.0, 0.0, RCIM_Cubic, RCTM_User, PerTick(0.1f), PerTick(0.1f)),
			MakeKey(0.5, 1.0, RCIM_Linear, RCTM_Break, PerTick(-0.37f), PerTick(1.3f)),
			MakeKey(1.0, 0.0, RCIM_Cubic, RCTM_User, PerTick(0.7f), PerTick(0.7f)) };
		FCurve PerTickRead;
		FString PerTickError;
		if (TestTrue(TEXT("The curve with tangents per tick reads back"), RoundTrip(PerTickCurve, TickMapping(), FShapeRules::RichCurve(), PerTickRead, PerTickError))
			&& TestEqual(TEXT("The curve with tangents per tick keeps its keys"), PerTickRead.Keys.Num(), PerTickCurve.Keys.Num()))
		{
			for (int32 Index = 0; Index < PerTickCurve.Keys.Num(); ++Index)
			{
				const FCurveKey& Written = PerTickCurve.Keys[Index];
				const FCurveKey& Got = PerTickRead.Keys[Index];
				TestTrue(FString::Printf(TEXT("Key %d's tangents per tick come back exactly"), Index),
					Got.ArriveTangent == Written.ArriveTangent && Got.LeaveTangent == Written.LeaveTangent);
			}
		}
	}

	// Weighted float sides away from the edges store no weight: their widths give the weights back
	{
		FRandomStream Random(20261202);
		FCurve Weighted;
		Weighted.Name = TEXT("WeightedSides");
		for (int32 Index = 0; Index < 200; ++Index)
		{
			const double Value = Random.FRandRange(-1.0f, 1.0f);
			const double ArriveTangent = Random.FRandRange(-3.0f, 3.0f);
			const double LeaveTangent = Random.FRandRange(-3.0f, 3.0f);
			const double ArriveWeight = Random.FRandRange(0.05f, 0.2f);
			const double LeaveWeight = Random.FRandRange(0.05f, 0.2f);
			Weighted.Keys.Add(MakeKey(Index * 0.5, Value, RCIM_Cubic, RCTM_Break, ArriveTangent, LeaveTangent, RCTWM_WeightedBoth, ArriveWeight, LeaveWeight));
		}
		Weighted = RoundedToFloat(Weighted);
		const auto CountStoredWeights = [](const pxr::TsSpline& Spline)
		{
			const pxr::TsKnotMap Knots = Spline.GetKnots();
			int32 NumStored = 0;
			int32 KnotIndex = 0;
			for (const pxr::TsKnot& Knot : Knots)
			{
				const bool bEdgeKnot = KnotIndex == 0 || KnotIndex + 1 == static_cast<int32>(Knots.size());
				if (!bEdgeKnot && (HasKnotKey(Knot, Keys::ArriveWeight) || HasKnotKey(Knot, Keys::LeaveWeight)))
				{
					++NumStored;
				}
				++KnotIndex;
			}
			return NumStored;
		};
		for (const bool bTickMapping : { true, false })
		{
			const FTimeMapping Mapping = bTickMapping ? TickMapping() : MakeMapping(30.0, 0.0);
			const TCHAR* What = bTickMapping ? TEXT("at the tick resolution") : TEXT("at 30 time codes per second");
			int32 NumStored = INDEX_NONE;
			bool bWeightedRead = false;
			FCurve WeightedRead;
			FString WeightedError;
			{
				FScopedUsdAllocs UsdAllocs;
				const FCurveAttributeData Data = CurveToUsd(Weighted, Mapping, SequencerRules());
				NumStored = CountStoredWeights(Data.Spline);
				bWeightedRead = UsdToCurve(Data, Mapping, WeightedRead, WeightedError);
			}
			TestEqual(FString::Printf(TEXT("Weighted float sides away from the edges store no weight %s"), What), NumStored, 0);
			if (TestTrue(FString::Printf(TEXT("The weighted curve %s reads back"), What), bWeightedRead))
			{
				TestCurvesEqual(*this, FString::Printf(TEXT("The weighted curve %s comes back identically"), What), Weighted, WeightedRead);
			}
		}
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesEdgeCasesTest,
	"Plugins.USDCurves.Splines.EdgeCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesEdgeCasesTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::SplineTestsPrivate;

	const TArray<FMappedCase> Cases = MakeEdgeCases();
	for (const FMappedCase& Case : Cases)
	{
		FCurve Read;
		FString Error;
		if (TestTrue(Case.Name + TEXT(" reads back"), RoundTrip(Case.Curve, Case.Mapping, Case.Rules, Read, Error)))
		{
			TestCurvesEqual(*this, Case.Name + TEXT(" comes back identically"), Case.Curve, Read);
		}
		else
		{
			AddInfo(Error);
		}
	}

	bool bNoKnots = false;
	bool bHeld = false;
	bool bStores = true;
	{
		FScopedUsdAllocs UsdAllocs;
		bNoKnots = CurveToUsd(FindCase(Cases, TEXT("DefaultOnlyFloat")), TickMapping(), SequencerRules()).Spline.GetKnots().empty();
		const pxr::TsSpline OneKey = CurveToUsd(FindCase(Cases, TEXT("OneKey")), TickMapping(), SequencerRules()).Spline;
		bHeld = OneKey.GetPreExtrapolation().mode == pxr::TsExtrapHeld && OneKey.GetPostExtrapolation().mode == pxr::TsExtrapHeld;
		bStores = StoresTangentsOrWeights(CurveToUsd(FindCase(Cases, TEXT("LargeValues")), MakeMapping(30.0, 0.0), SequencerRules()).Spline);
	}
	TestTrue(TEXT("A curve with no keys writes no knots"), bNoKnots);
	TestTrue(TEXT("One key is held both ways in the spline"), bHeld);
	TestFalse(TEXT("Large float values with small tangents store no tangent or weight"), bStores);
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesVersionTest,
	"Plugins.USDCurves.Splines.Version",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesVersionTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;

	FCurve Curve;
	Curve.Name = TEXT("Newer");
	Curve.Keys = { MakeKey(0.0, 1.0) };
	bool bRead = true;
	FCurve Read;
	FString Error;
	{
		FScopedUsdAllocs UsdAllocs;
		FCurveAttributeData Data = CurveToUsd(Curve, TickMapping(), SequencerRules());
		Data.CustomData.SetValueAtPath(Keys::Version, pxr::VtValue(2));
		bRead = UsdToCurve(Data, TickMapping(), Read, Error);
	}
	TestFalse(TEXT("A newer curve:version isn't read"), bRead);
	TestTrue(FString::Printf(TEXT("The error says the version is newer (%s)"), *Error), Error.Contains(TEXT("newer")));
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
