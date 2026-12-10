// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesAdapters.h"
#include "USDCurvesConversion.h"
#include "USDCurvesTime.h"
#include "USDMemory.h"

#if USE_USD_SDK
namespace UE::USDCurves::Tests::AdapterTestsPrivate
{
	void AddRichKey(FRichCurve& Curve, float Time, float Value, ERichCurveInterpMode InterpMode, ERichCurveTangentMode TangentMode = RCTM_User,
		float ArriveTangent = 0.0f, float LeaveTangent = 0.0f, ERichCurveTangentWeightMode WeightMode = RCTWM_WeightedNone, float ArriveWeight = 0.0f, float LeaveWeight = 0.0f)
	{
		FRichCurveKey& Key = Curve.GetKey(Curve.AddKey(Time, Value));
		Key.InterpMode = InterpMode;
		Key.TangentMode = TangentMode;
		Key.TangentWeightMode = WeightMode;
		Key.ArriveTangent = ArriveTangent;
		Key.LeaveTangent = LeaveTangent;
		Key.ArriveTangentWeight = ArriveWeight;
		Key.LeaveTangentWeight = LeaveWeight;
	}

	bool RichKeysEqual(const FRichCurve& A, const FRichCurve& B)
	{
		const TArray<FRichCurveKey>& KeysA = A.GetConstRefOfKeys();
		const TArray<FRichCurveKey>& KeysB = B.GetConstRefOfKeys();
		if (KeysA.Num() != KeysB.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < KeysA.Num(); ++Index)
		{
			const FRichCurveKey& KeyA = KeysA[Index];
			const FRichCurveKey& KeyB = KeysB[Index];
			if (KeyA.Time != KeyB.Time || KeyA.Value != KeyB.Value || KeyA.InterpMode != KeyB.InterpMode || KeyA.TangentMode != KeyB.TangentMode
				|| KeyA.TangentWeightMode != KeyB.TangentWeightMode || KeyA.ArriveTangent != KeyB.ArriveTangent || KeyA.LeaveTangent != KeyB.LeaveTangent
				|| KeyA.ArriveTangentWeight != KeyB.ArriveTangentWeight || KeyA.LeaveTangentWeight != KeyB.LeaveTangentWeight)
			{
				return false;
			}
		}
		return A.PreInfinityExtrap == B.PreInfinityExtrap && A.PostInfinityExtrap == B.PostInfinityExtrap && A.GetDefaultValue() == B.GetDefaultValue();
	}

	/** The curve through CurveToUsd under FRichCurve's rules, a .usdc file and UsdToCurve. Opens its own FScopedUsdAllocs scope. */
	bool ThroughUsdc(const FCurve& Curve, FCurve& OutCurve, FString& OutError)
	{
		FScopedUsdAllocs UsdAllocs;
		return UsdToCurve(ThroughFile(CurveToUsd(Curve, TickMapping(), FShapeRules::RichCurve()), TEXT(".usdc")), TickMapping(), OutCurve, OutError);
	}

	bool ThroughUsdc(const FDiscreteCurve& Curve, FDiscreteCurve& OutCurve, FString& OutError)
	{
		FScopedUsdAllocs UsdAllocs;
		return UsdToDiscreteCurve(ThroughFile(DiscreteCurveToUsd(Curve, TickMapping()), TEXT(".usdc")), TickMapping(), OutCurve, OutError);
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesAdaptersRoundTripTest,
	"Plugins.USDCurves.Adapters.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesAdaptersRoundTripTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::AdapterTestsPrivate;

	FString Error;

	FRichCurve Rich;
	AddRichKey(Rich, 0.0f, 0.0f, RCIM_Cubic, RCTM_User, 1.0f, 1.0f, RCTWM_WeightedBoth, 0.4f, 0.6f);
	AddRichKey(Rich, 0.5f, 1.0f, RCIM_Linear);
	AddRichKey(Rich, 1.0f, 2.0f, RCIM_Constant);
	AddRichKey(Rich, 1.5f, 0.5f, RCIM_None, RCTM_Break, 0.25f, -0.75f);
	Rich.PostInfinityExtrap = RCCE_Cycle;
	Rich.SetDefaultValue(1.5f);
	FCurve RichRead;
	if (TestTrue(TEXT("An FRichCurve reads back"), ThroughUsdc(FromRichCurve(Rich, TEXT("Rich")), RichRead, Error)))
	{
		FRichCurve RichBack;
		ToRichCurve(RichRead, RichBack);
		TestTrue(TEXT("An FRichCurve comes back identically"), RichKeysEqual(Rich, RichBack));
	}

	FSimpleCurve Simple;
	Simple.SetKeyInterpMode(RCIM_Linear);
	Simple.AddKey(0.0f, 1.0f);
	Simple.AddKey(0.25f, 3.0f);
	Simple.AddKey(1.0f, -2.0f);
	FCurve SimpleRead;
	if (TestTrue(TEXT("An FSimpleCurve reads back"), ThroughUsdc(FromSimpleCurve(Simple, TEXT("Simple")), SimpleRead, Error)))
	{
		FSimpleCurve SimpleBack;
		ToSimpleCurve(SimpleRead, SimpleBack);
		const TArray<FSimpleCurveKey>& Keys = Simple.GetConstRefOfKeys();
		const TArray<FSimpleCurveKey>& BackKeys = SimpleBack.GetConstRefOfKeys();
		bool bSame = Keys.Num() == BackKeys.Num() && Simple.InterpMode == SimpleBack.InterpMode && Simple.GetDefaultValue() == SimpleBack.GetDefaultValue();
		for (int32 Index = 0; bSame && Index < Keys.Num(); ++Index)
		{
			bSame = Keys[Index].Time == BackKeys[Index].Time && Keys[Index].Value == BackKeys[Index].Value;
		}
		TestTrue(TEXT("An FSimpleCurve comes back identically"), bSame);
	}

	FIntegralCurve Integral;
	Integral.AddKey(0.0f, 3);
	Integral.AddKey(0.5f, -2);
	Integral.AddKey(1.0f, 7);
	Integral.SetDefaultValue(4);
	Integral.SetUseDefaultValueBeforeFirstKey(true);
	FDiscreteCurve IntegralRead;
	if (TestTrue(TEXT("An FIntegralCurve reads back"), ThroughUsdc(FromIntegralCurve(Integral, TEXT("Integral")), IntegralRead, Error)))
	{
		FIntegralCurve IntegralBack;
		ToIntegralCurve(IntegralRead, IntegralBack);
		TestDiscreteCurvesEqual(*this, TEXT("An FIntegralCurve comes back identically"), FromIntegralCurve(Integral, TEXT("Integral")), FromIntegralCurve(IntegralBack, TEXT("Integral")));
	}

	FNameCurve Names;
	Names.AddKey(0.0f, FName(TEXT("Idle")));
	Names.AddKey(0.75f, FName(TEXT("Run")));
	FDiscreteCurve NamesRead;
	if (TestTrue(TEXT("An FNameCurve reads back"), ThroughUsdc(FromNameCurve(Names, TEXT("Names")), NamesRead, Error)))
	{
		FNameCurve NamesBack;
		ToNameCurve(NamesRead, NamesBack);
		TestDiscreteCurvesEqual(*this, TEXT("An FNameCurve comes back identically"), FromNameCurve(Names, TEXT("Names")), FromNameCurve(NamesBack, TEXT("Names")));
	}

	FStringCurve Strings;
	Strings.AddKey(0.0f, TEXT("a"));
	Strings.AddKey(1.0f, TEXT("b"));
	Strings.SetDefaultValue(TEXT("x"));
	FDiscreteCurve StringsRead;
	if (TestTrue(TEXT("An FStringCurve reads back"), ThroughUsdc(FromStringCurve(Strings, TEXT("Strings")), StringsRead, Error)))
	{
		FStringCurve StringsBack;
		ToStringCurve(StringsRead, StringsBack);
		TestDiscreteCurvesEqual(*this, TEXT("An FStringCurve comes back identically"), FromStringCurve(Strings, TEXT("Strings")), FromStringCurve(StringsBack, TEXT("Strings")));
	}
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesAdaptersEngineCurvesTest,
	"Plugins.USDCurves.Adapters.EngineCurves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesAdaptersEngineCurvesTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;

	FSimpleCurve NoneSimple;
	NoneSimple.SetKeyInterpMode(RCIM_None);
	NoneSimple.AddKey(0.0f, 0.0f);
	NoneSimple.AddKey(1.0f, 1.0f);
	const FCurve FromNone = FromSimpleCurve(NoneSimple, TEXT("None"));
	TestTrue(TEXT("An FSimpleCurve with None interpolation reads as Linear keys, as it evaluates"),
		FromNone.Keys.Num() == 2 && FromNone.Keys[0].InterpMode == RCIM_Linear && FromNone.Keys[1].InterpMode == RCIM_Linear);

	const auto CountHandles = [](const FIndexedCurve& Curve)
	{
		int32 Count = 0;
		for (TArray<FKeyHandle>::TConstIterator It = Curve.GetKeyHandleIterator(); It; ++It)
		{
			++Count;
		}
		return Count;
	};
	FCurve Replacement;
	Replacement.ValueType = ECurveValueType::Float;
	Replacement.Keys = { MakeKey(1.0, 2.0), MakeKey(0.0, 1.0) };
	FRichCurve Rich;
	Rich.AddKey(0.0f, 0.0f);
	Rich.AddKey(2.0f, 3.0f);
	Rich.AddKey(3.0f, 4.0f);
	ToRichCurve(Replacement, Rich);
	TestEqual(TEXT("An FRichCurve keeps only the new keys' handles"), CountHandles(Rich), Rich.GetNumKeys());
	FSimpleCurve Simple;
	Simple.AddKey(0.0f, 0.0f);
	Simple.AddKey(2.0f, 3.0f);
	Simple.AddKey(3.0f, 4.0f);
	ToSimpleCurve(Replacement, Simple);
	TestEqual(TEXT("An FSimpleCurve keeps only the new keys' handles"), CountHandles(Simple), Simple.GetNumKeys());
	const TArray<FSimpleCurveKey>& SimpleKeys = Simple.GetConstRefOfKeys();
	TestTrue(TEXT("An FSimpleCurve takes keys given out of order in time order"), SimpleKeys.Num() == 2 && SimpleKeys[0].Time == 0.0f && SimpleKeys[1].Time == 1.0f);

	FStringCurve Strings;
	Strings.AddKey(1.0f, TEXT("Run"));
	TestTrue(TEXT("An FStringCurve uses its default before the first key"), FromStringCurve(Strings, TEXT("Strings")).bUseDefaultValueBeforeFirstKey);

	// Keys closer than a float step, as space and constraint switches key a tick apart, stay apart and in order
	const double Late = 1024.0;
	const double OneTick = 1.0 / 24000.0;
	FCurve Close;
	Close.ValueType = ECurveValueType::Float;
	Close.Keys = { MakeKey(Late, 1.0, RCIM_Constant), MakeKey(Late + OneTick, 2.0, RCIM_Constant) };
	FRichCurve CloseRich;
	ToRichCurve(Close, CloseRich);
	const TArray<FRichCurveKey>& CloseKeys = CloseRich.GetConstRefOfKeys();
	TestTrue(TEXT("Keys a tick apart late in an FRichCurve stay apart and in order"), CloseKeys.Num() == 2 && CloseKeys[0].Time < CloseKeys[1].Time
		&& CloseKeys[0].Value == 1.0f && CloseKeys[1].Value == 2.0f);
	FDiscreteCurve CloseInts;
	CloseInts.ValueType = EDiscreteValueType::Int;
	CloseInts.Times = { Late, Late + OneTick };
	CloseInts.IntValues = { 1, 2 };
	FIntegralCurve CloseIntegral;
	ToIntegralCurve(CloseInts, CloseIntegral);
	TestEqual(TEXT("Keys a tick apart late in an FIntegralCurve stay in order"), CloseIntegral.Evaluate(2048.0f, 0), 2);

	// USD holds the first sample before it, and so does an FStringCurve made from a curve that doesn't use its default there
	FDiscreteCurve Held;
	Held.ValueType = EDiscreteValueType::String;
	Held.Times = { 1.0 };
	Held.StringValues = { TEXT("Run") };
	FStringCurve HeldStrings;
	ToStringCurve(Held, HeldStrings);
	TestEqual(TEXT("An FStringCurve holds the first key before it"), HeldStrings.Eval(0.0f, FString()), FString(TEXT("Run")));
#endif // USE_USD_SDK
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesSplinesEvaluateLikeRichCurveTest,
	"Plugins.USDCurves.Splines.EvaluateLikeRichCurve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesSplinesEvaluateLikeRichCurveTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::AdapterTestsPrivate;

	TArray<TPair<const TCHAR*, FRichCurve>> Curves;
	{
		FRichCurve& Weighted = Curves.Emplace_GetRef(TEXT("WeightedWithLinearExtrapolation"), FRichCurve()).Value;
		AddRichKey(Weighted, 0.0f, 0.0f, RCIM_Cubic, RCTM_User, 2.0f, 2.0f, RCTWM_WeightedBoth, 0.5f, 0.5f);
		AddRichKey(Weighted, 1.0f, 1.0f, RCIM_Cubic, RCTM_Break, -1.0f, 3.0f, RCTWM_WeightedBoth, 0.3f, 0.8f);
		AddRichKey(Weighted, 2.0f, 0.0f, RCIM_Cubic);
		Weighted.PreInfinityExtrap = RCCE_Linear;
		Weighted.PostInfinityExtrap = RCCE_Linear;
	}
	{
		FRichCurve& None = Curves.Emplace_GetRef(TEXT("NoneBeforeCubic"), FRichCurve()).Value;
		AddRichKey(None, 0.0f, 0.0f, RCIM_None, RCTM_User, 1.0f, 1.0f);
		AddRichKey(None, 1.0f, 2.0f, RCIM_Cubic);
		AddRichKey(None, 2.0f, 1.0f, RCIM_Cubic);
	}
	{
		FRichCurve& Looping = Curves.Emplace_GetRef(TEXT("CycleAndOscillate"), FRichCurve()).Value;
		AddRichKey(Looping, 0.0f, 0.0f, RCIM_Cubic, RCTM_User, 1.0f, 1.0f);
		AddRichKey(Looping, 0.5f, 1.0f, RCIM_Linear);
		AddRichKey(Looping, 1.0f, 0.0f, RCIM_Cubic, RCTM_User, -1.0f, -1.0f);
		Looping.PreInfinityExtrap = RCCE_Cycle;
		Looping.PostInfinityExtrap = RCCE_Oscillate;
	}

	const FTimeMapping Mapping = MakeMapping(24.0, 0.0);
	for (const TPair<const TCHAR*, FRichCurve>& Entry : Curves)
	{
		const FRichCurve& Rich = Entry.Value;
		const float LastTime = Rich.GetConstRefOfKeys().Last().Time;
		int32 NumMismatches = 0;
		FString FirstMismatch;
		{
			FScopedUsdAllocs UsdAllocs;
			const FCurveAttributeData Data = CurveToUsd(FromRichCurve(Rich, Entry.Key), Mapping, FShapeRules::RichCurve());
			for (double Seconds = -1.0; Seconds <= LastTime + 1.0; Seconds += 1.0 / 60.0)
			{
				float SplineValue = 0.0f;
				Data.Spline.Eval(Time::SecondsToTimeCode(Seconds, Mapping), &SplineValue);
				const float RichValue = Rich.Eval(static_cast<float>(Seconds));
				if (FMath::Abs(SplineValue - RichValue) > 1.e-3f * FMath::Max(1.0f, FMath::Abs(RichValue)))
				{
					if (NumMismatches++ == 0)
					{
						FirstMismatch = FString::Printf(TEXT("at %.4f s the spline gives %g and FRichCurve %g"), Seconds, SplineValue, RichValue);
					}
				}
			}
		}
		if (!TestEqual(FString::Printf(TEXT("%s evaluates as FRichCurve does"), Entry.Key), NumMismatches, 0))
		{
			AddInfo(FirstMismatch);
		}
	}
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
