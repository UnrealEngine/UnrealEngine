// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Automation
{

FString GetTraceInsightsUnitTestBaseName()
{
	return FString(TestNames::UnitTests) + TEXT("TraceInsights.");
}

//This test is a stub for Unreal Insights Automation Unit Tests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceInsightsUnitTest, GetTraceInsightsUnitTestBaseName() + TEXT("Example"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FTraceInsightsUnitTest::RunTest(const FString& Parameters)
{
	return true;
}

} //namespace UE::Insights::Automation
