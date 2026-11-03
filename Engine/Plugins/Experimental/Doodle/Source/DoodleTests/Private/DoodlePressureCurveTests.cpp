// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Templates/Tuple.h"
#include "Tools/DoodleSlatePressureCurve.h"
#include <limits>

namespace UE::Doodle
{
namespace Tests
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDoodlePressureCurveTest, "VirtualProduction.Doodle.Tools.PressureCurve", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)
bool FDoodlePressureCurveTest::RunTest(const FString& InParameters)
{
	bool bResult = true;

	{
		const float NoCurvePressures[] =
			{
				0.f,
				0.5f,
				1.f,
				-1.f,
				2.f,
				std::numeric_limits<float>::quiet_NaN()
			};

		for (float Pressure : NoCurvePressures)
		{
			bResult &= TestEqual(*FString::Printf(TEXT("No curve keeps the full width at pressure %f"), Pressure), EvaluatePressureCurve(ESlatePressureCurve::None, Pressure), 1.f);
		}
	}

	bResult &= TestEqual(TEXT("Unknown curve keeps the full width"), EvaluatePressureCurve(static_cast<ESlatePressureCurve>(0xFF), 0.5f), 1.f);

	const TPair<ESlatePressureCurve, const TCHAR*> Curves[] =
		{
			{
				ESlatePressureCurve::Linear,
				TEXT("Linear")
			},
		};

	for (const TPair<ESlatePressureCurve, const TCHAR*>& CurveAndName : Curves)
	{
		const ESlatePressureCurve Curve = CurveAndName.Key;
		const TCHAR* CurveName = CurveAndName.Value;

		bResult &= TestEqual(*FString::Printf(TEXT("%s keeps the minimum width at no pressure"), CurveName), EvaluatePressureCurve(Curve, 0.f), MinStrokeScale);
		bResult &= TestEqual(*FString::Printf(TEXT("%s reaches the maximum width at full pressure"), CurveName), EvaluatePressureCurve(Curve, 1.f), MaxStrokeScale);
		bResult &= TestEqual(*FString::Printf(TEXT("%s clamps pressure below 0"), CurveName), EvaluatePressureCurve(Curve, -1.f), MinStrokeScale);
		bResult &= TestEqual(*FString::Printf(TEXT("%s clamps pressure above 1"), CurveName), EvaluatePressureCurve(Curve, 2.f), MaxStrokeScale);

		bool bValidPressureCurve = true;

		constexpr int32 StepCount = 100;

		float PreviousScale = EvaluatePressureCurve(Curve, 0.f);
		for (int32 Step = 1; Step <= StepCount; ++Step)
		{
			const float Scale = EvaluatePressureCurve(Curve, static_cast<float>(Step) / StepCount);
			if (Scale < PreviousScale)
			{
				bValidPressureCurve = false;
				break;
			}
			PreviousScale = Scale;
		}

		bResult &= TestTrue(*FString::Printf(TEXT("%s is a valid pressure curve (Scale >= Previous scale as pressure increases)"), CurveName), bValidPressureCurve);
	}

	return bResult;
}

} // Tests
} // UE::Doodle

#endif // WITH_DEV_AUTOMATION_TESTS
