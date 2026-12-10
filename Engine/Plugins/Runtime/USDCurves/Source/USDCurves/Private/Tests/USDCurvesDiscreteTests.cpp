// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Tests/USDCurvesTestUtils.h"
#include "USDCurvesConversion.h"
#include "USDCurvesKeys.h"
#include "USDMemory.h"

#if USE_USD_SDK
namespace UE::USDCurves::Tests::DiscreteTestsPrivate
{
	FDiscreteCurve MakeDiscreteCurve(const TCHAR* Name, EDiscreteValueType Type, TArray<double> Times)
	{
		FDiscreteCurve Curve;
		Curve.Name = Name;
		Curve.ValueType = Type;
		Curve.Times = MoveTemp(Times);
		return Curve;
	}

	TArray<FDiscreteCurve> MakeDiscreteCases()
	{
		TArray<FDiscreteCurve> Cases;

		FDiscreteCurve& Bool = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Bool"), EDiscreteValueType::Bool, { 0.0, 0.5 }));
		Bool.BoolValues = { true, false };
		Bool.bHasDefaultValue = true;
		Bool.BoolDefault = true;

		FDiscreteCurve& Int = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Int"), EDiscreteValueType::Int, { 0.0, 1.0 }));
		Int.IntValues = { 3, -7 };
		Int.bUseDefaultValueBeforeFirstKey = true;
		Int.bHasDefaultValue = true;
		Int.IntDefault = 9;

		FDiscreteCurve& Enum = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Enum"), EDiscreteValueType::Enum, { 0.0, 0.25 }));
		Enum.IntValues = { 2, 5 };
		Enum.EnumPath = TEXT("/Script/Engine.ERichCurveInterpMode");

		FDiscreteCurve& Name = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Name"), EDiscreteValueType::Name, { 0.0, 2.0 }));
		Name.NameValues = { FName(TEXT("Idle")), FName(TEXT("Run")) };

		FDiscreteCurve& String = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("String"), EDiscreteValueType::String, { 0.0, 1.0 }));
		String.StringValues = { TEXT("a"), TEXT("b c") };
		String.PostInfinity = RCCE_Cycle;

		FDiscreteCurve& DefaultOnly = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("DefaultOnly"), EDiscreteValueType::Int, {}));
		DefaultOnly.bHasDefaultValue = true;
		DefaultOnly.IntDefault = 4;

		FDiscreteCurve& Timecode = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Timecode"), EDiscreteValueType::Bool, { 0.0 }));
		Timecode.BoolValues = { true };
		Timecode.Timecode = FCurveTimecode();
		Timecode.Timecode->Timecode = MakeTimecode(10, 0, 0, 0, true);
		Timecode.Timecode->Rate = FFrameRate(30000, 1001);
		Timecode.Timecode->Seconds = 0.25;
		Timecode.Timecode->Slate = TEXT("Scene 4 Take 2");

		FDiscreteCurve& Wide = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("Int64"), EDiscreteValueType::Int64, { 0.0, 0.5 }));
		Wide.Int64Values = { 5000000000LL, -9000000000000000000LL };
		Wide.bHasDefaultValue = true;
		Wide.Int64Default = int64(1) << 40;

		FDiscreteCurve& EnumWithoutPath = Cases.Add_GetRef(MakeDiscreteCurve(TEXT("EnumWithoutPath"), EDiscreteValueType::Enum, { 0.0 }));
		EnumWithoutPath.IntValues = { 1 };
		return Cases;
	}
}
#endif // USE_USD_SDK

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesDiscreteRoundTripTest,
	"Plugins.USDCurves.Discrete.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesDiscreteRoundTripTest::RunTest(const FString& Parameters)
{
#if USE_USD_SDK
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests;
	using namespace UE::USDCurves::Tests::DiscreteTestsPrivate;

	for (const FDiscreteCurve& Curve : MakeDiscreteCases())
	{
		for (const TCHAR* Through : { TEXT("memory"), TEXT(".usda"), TEXT(".usdc") })
		{
			const FString What = FString::Printf(TEXT("%s through %s"), *Curve.Name, Through);
			FDiscreteCurve Read;
			FString Error;
			bool bRead = false;
			{
				FScopedUsdAllocs UsdAllocs;
				const FCurveAttributeData Written = DiscreteCurveToUsd(Curve, TickMapping());
				const FCurveAttributeData Data = FCString::Strcmp(Through, TEXT("memory")) == 0 ? Written : ThroughFile(Written, Through);
				bRead = UsdToDiscreteCurve(Data, TickMapping(), Read, Error);
			}
			if (TestTrue(What + TEXT(" reads back"), bRead))
			{
				TestDiscreteCurvesEqual(*this, What + TEXT(" comes back identically"), Curve, Read);
			}
			else
			{
				AddInfo(Error);
			}
		}
	}

	// The default-before-first-key key is written only when it is on
	bool bWrittenWhenOff = true;
	bool bWrittenWhenOn = false;
	{
		FScopedUsdAllocs UsdAllocs;
		FDiscreteCurve Curve = MakeDiscreteCases()[1];
		bWrittenWhenOn = DiscreteCurveToUsd(Curve, TickMapping()).CustomData.GetValueAtPath(Keys::UseDefaultValueBeforeFirstKey) != nullptr;
		Curve.bUseDefaultValueBeforeFirstKey = false;
		bWrittenWhenOff = DiscreteCurveToUsd(Curve, TickMapping()).CustomData.GetValueAtPath(Keys::UseDefaultValueBeforeFirstKey) != nullptr;
	}
	TestTrue(TEXT("curve:useDefaultValueBeforeFirstKey is written when on"), bWrittenWhenOn);
	TestFalse(TEXT("curve:useDefaultValueBeforeFirstKey isn't written when off"), bWrittenWhenOff);

	// An enum curve without an enum path writes no curve:enum
	bool bEnumWritten = true;
	{
		FScopedUsdAllocs UsdAllocs;
		bEnumWritten = DiscreteCurveToUsd(MakeDiscreteCases().Last(), TickMapping()).CustomData.GetValueAtPath(Keys::Enum) != nullptr;
	}
	TestFalse(TEXT("An enum curve without an enum path writes no curve:enum"), bEnumWritten);

	// Names, strings and enum paths compare case-sensitively
	{
		const TArray<FDiscreteCurve> Cases = MakeDiscreteCases();
		FDiscreteCurve NameCase = Cases[3];
		NameCase.NameValues[0] = FName(TEXT("IDLE"));
		FDiscreteCurve StringCase = Cases[4];
		StringCase.StringValues[0] = TEXT("A");
		FDiscreteCurve EnumCase = Cases[2];
		EnumCase.EnumPath = Cases[2].EnumPath.ToLower();
		FDiscreteCurve CurveNameCase = Cases[4];
		CurveNameCase.Name = Cases[4].Name.ToUpper();
		TestFalse(TEXT("Name curves whose values differ only in case aren't equal"), NameCase == Cases[3]);
		TestFalse(TEXT("String curves whose values differ only in case aren't equal"), StringCase == Cases[4]);
		TestFalse(TEXT("Enum curves whose enum paths differ only in case aren't equal"), EnumCase == Cases[2]);
		TestFalse(TEXT("Discrete curves whose names differ only in case aren't equal"), CurveNameCase == Cases[4]);
	}

	// A numeric attribute isn't a discrete curve
	bool bReadNumeric = true;
	FString Error;
	{
		FScopedUsdAllocs UsdAllocs;
		FCurve Numeric;
		Numeric.Keys = { MakeKey(0.0, 1.0) };
		FDiscreteCurve Read;
		bReadNumeric = UsdToDiscreteCurve(CurveToUsd(Numeric, TickMapping(), SequencerRules()), TickMapping(), Read, Error);
	}
	TestFalse(TEXT("A float curve isn't read as a discrete curve"), bReadNumeric);
	TestTrue(FString::Printf(TEXT("The error says so (%s)"), *Error), Error.Contains(TEXT("not a discrete curve")));
#endif // USE_USD_SDK
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
