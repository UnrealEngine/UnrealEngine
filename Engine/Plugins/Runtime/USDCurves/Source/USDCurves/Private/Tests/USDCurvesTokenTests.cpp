// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS

#include "Misc/CString.h"
#include "USDCurvesTokens.h"
#include "USDCurvesTypes.h"

namespace UE::USDCurves::Tests::TokenTestsPrivate
{
	bool IsToken(const char* Token, const char* Expected)
	{
		return Token && FCStringAnsi::Strcmp(Token, Expected) == 0;
	}

	template<typename EnumType>
	bool RoundTrips(EnumType Value, EnumType Other)
	{
		EnumType Read = Other;
		return Tokens::FromToken(Tokens::ToToken(Value), Read) && Read == Value;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTokensRoundTripTest,
	"Plugins.USDCurves.Tokens.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTokensRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::USDCurves;
	using namespace UE::USDCurves::Tests::TokenTestsPrivate;

	for (const ERichCurveTangentMode Mode : { RCTM_Auto, RCTM_User, RCTM_Break, RCTM_None, RCTM_SmartAuto })
	{
		TestTrue(FString::Printf(TEXT("Tangent mode %d round trips"), static_cast<int32>(Mode)), RoundTrips(Mode, Mode == RCTM_User ? RCTM_Break : RCTM_User));
	}
	for (const ERichCurveTangentWeightMode Mode : { RCTWM_WeightedNone, RCTWM_WeightedArrive, RCTWM_WeightedLeave, RCTWM_WeightedBoth })
	{
		TestTrue(FString::Printf(TEXT("Weight mode %d round trips"), static_cast<int32>(Mode)), RoundTrips(Mode, Mode == RCTWM_WeightedBoth ? RCTWM_WeightedNone : RCTWM_WeightedBoth));
	}
	for (const ERichCurveInterpMode Mode : { RCIM_Linear, RCIM_Constant, RCIM_Cubic, RCIM_None })
	{
		TestTrue(FString::Printf(TEXT("Interpolation %d round trips"), static_cast<int32>(Mode)), RoundTrips(Mode, Mode == RCIM_Cubic ? RCIM_Linear : RCIM_Cubic));
	}
	for (const ERichCurveExtrapolation Extrapolation : { RCCE_Cycle, RCCE_CycleWithOffset, RCCE_Oscillate, RCCE_Linear, RCCE_Constant, RCCE_None })
	{
		TestTrue(FString::Printf(TEXT("Extrapolation %d round trips"), static_cast<int32>(Extrapolation)),
			RoundTrips(Extrapolation, Extrapolation == RCCE_Constant ? RCCE_Linear : RCCE_Constant));
	}

	TestTrue(TEXT("SmartAuto's token"), IsToken(Tokens::ToToken(RCTM_SmartAuto), "SmartAuto"));
	TestTrue(TEXT("Weighted both's token"), IsToken(Tokens::ToToken(RCTWM_WeightedBoth), "Both"));
	TestTrue(TEXT("Weighted none's token"), IsToken(Tokens::ToToken(RCTWM_WeightedNone), "None"));
	TestTrue(TEXT("Cubic's token"), IsToken(Tokens::ToToken(RCIM_Cubic), "Cubic"));
	TestTrue(TEXT("Cycle with offset's token"), IsToken(Tokens::ToToken(RCCE_CycleWithOffset), "CycleWithOffset"));

	ERichCurveTangentMode Unchanged = RCTM_Break;
	TestFalse(TEXT("An unknown token isn't read"), Tokens::FromToken("Sideways", Unchanged));
	TestFalse(TEXT("A null token isn't read"), Tokens::FromToken(nullptr, Unchanged));
	TestTrue(TEXT("A failed read leaves the mode alone"), Unchanged == RCTM_Break);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUSDCurvesTokensShapeRulesTest,
	"Plugins.USDCurves.Tokens.ShapeRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FUSDCurvesTokensShapeRulesTest::RunTest(const FString& Parameters)
{
	const UE::USDCurves::FShapeRules Rules = UE::USDCurves::FShapeRules::RichCurve();
	TestTrue(TEXT("FRichCurve's shape rules are all off"),
		!Rules.bLinearToCubicIsCurve && !Rules.bAvoidOverlappingWeightedTangents && !Rules.bLinearExtrapolationFromEdgeKey && !Rules.bNoneInterpolationIsHeld);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_USDCURVES_TESTS
