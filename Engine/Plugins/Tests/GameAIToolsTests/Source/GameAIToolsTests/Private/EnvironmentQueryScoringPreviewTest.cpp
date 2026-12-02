// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "EnvironmentQueryEditorSubsystem.h"
#include "GameAIToolsTestHelpers.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryScoringPreviewTest, "AI.EQS.EditorTools.ScoringPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryScoringPreviewTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests;

	UEnvironmentQueryEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEnvironmentQueryEditorSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("The EQS editor subsystem exists"), Subsystem))
	{
		return false;
	}

	// a test just created has no preview cached; the read computes one and leaves the cache empty
	TStrongObjectPtr<UEnvQueryTest_Distance> Fresh(NewObject<UEnvQueryTest_Distance>(GetTransientPackage(), NAME_None, RF_Transient));
	TestEqual(TEXT("A new test has no cached preview"), Fresh->PreviewData.Samples.Num(), 0);
	TestEqual(TEXT("GetScoringPreview computes the built-in equation's samples"), Subsystem->GetScoringPreview(Fresh.Get()).Samples.Num(),
		static_cast<int32>(FEnvQueryTestScoringPreview::DefaultSamplesCount));
	TestEqual(TEXT("and leaves the test's cached preview empty"), Fresh->PreviewData.Samples.Num(), 0);

	// the copy matches the engine's computation for every setting it reads
	TStrongObjectPtr<UEnvQueryTest_Distance> Test(NewObject<UEnvQueryTest_Distance>(GetTransientPackage(), NAME_None, RF_Transient));
	const EEnvTestScoreEquation::Type Equations[] = { EEnvTestScoreEquation::Linear, EEnvTestScoreEquation::Square, EEnvTestScoreEquation::InverseLinear
		, EEnvTestScoreEquation::SquareRoot, EEnvTestScoreEquation::Constant };
	const EEnvQueryTestClamping::Type Clampings[] = { EEnvQueryTestClamping::None, EEnvQueryTestClamping::SpecifiedValue, EEnvQueryTestClamping::FilterThreshold };
	const EEnvTestFilterType::Type FilterTypes[] = { EEnvTestFilterType::Minimum, EEnvTestFilterType::Maximum, EEnvTestFilterType::Range, EEnvTestFilterType::Match };
	const EEnvTestPurpose::Type Purposes[] = { EEnvTestPurpose::Filter, EEnvTestPurpose::Score, EEnvTestPurpose::FilterAndScore };
	int32 NumMismatches = 0;
	for (const EEnvTestScoreEquation::Type Equation : Equations)
	{
		for (const float Factor : { 1.f, -1.f })
		{
			for (const EEnvQueryTestClamping::Type ClampMin : Clampings)
			{
				for (const EEnvQueryTestClamping::Type ClampMax : Clampings)
				{
					for (const EEnvTestFilterType::Type FilterType : FilterTypes)
					{
						for (const EEnvTestPurpose::Type Purpose : Purposes)
						{
							Test->ScoringEquation = Equation;
							Test->ScoringFactor.DefaultValue = Factor;
							Test->ClampMinType = ClampMin;
							Test->ClampMaxType = ClampMax;
							Test->FilterType = FilterType;
							Test->TestPurpose = Purpose;
							const FEnvQueryScoringPreview Preview = Subsystem->GetScoringPreview(Test.Get());
							Test->UpdatePreviewData();
							const FEnvQueryTestScoringPreview& Expected = Test->PreviewData;
							const bool bMatches = Preview.Samples == Expected.Samples
								&& Preview.bShowFilterLow == !!Expected.bShowFilterLow && Preview.FilterLow == Expected.FilterLow
								&& Preview.bShowFilterHigh == !!Expected.bShowFilterHigh && Preview.FilterHigh == Expected.FilterHigh
								&& Preview.bShowClampMin == !!Expected.bShowClampMin && Preview.ClampMin == Expected.ClampMin
								&& Preview.bShowClampMax == !!Expected.bShowClampMax && Preview.ClampMax == Expected.ClampMax;
							if (!bMatches && NumMismatches++ < 10)
							{
								AddError(FString::Printf(TEXT("GetScoringPreview differs from UpdatePreviewData: equation %d, factor %.0f, clamp min %d, clamp max %d, filter %d, purpose %d"),
									static_cast<int32>(Equation), Factor, static_cast<int32>(ClampMin), static_cast<int32>(ClampMax), static_cast<int32>(FilterType), static_cast<int32>(Purpose)));
							}
						}
					}
				}
			}
		}
	}
	TestEqual(TEXT("GetScoringPreview matches UpdatePreviewData for every combination"), NumMismatches, 0);

	TestRaises(*this, TEXT("GetScoringPreview(None)"), TEXT("got None"), [Subsystem] { Subsystem->GetScoringPreview(nullptr); });
	UEnvQueryTest* DefaultTest = GetMutableDefault<UEnvQueryTest_Distance>();
	TestRaises(*this, TEXT("GetScoringPreview(CDO)"), TEXT("class default object"), [Subsystem, DefaultTest] { Subsystem->GetScoringPreview(DefaultTest); });
	Test->ScoringEquation = static_cast<EEnvTestScoreEquation::Type>(99);
	UEnvQueryTest* RawTest = Test.Get();
	TestRaises(*this, TEXT("GetScoringPreview with an unknown equation"), TEXT("unknown scoring equation"), [Subsystem, RawTest] { Subsystem->GetScoringPreview(RawTest); });
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
