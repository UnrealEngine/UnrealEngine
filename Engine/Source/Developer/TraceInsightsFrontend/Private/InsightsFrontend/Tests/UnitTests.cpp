// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "TestUtils.h"

namespace UE::Insights::Automation
{

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceInsightsFrontendUnitTest, TestNames::GetFrontendUnitTestBaseName() + TEXT("Example"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FTraceInsightsFrontendUnitTest::RunTest(const FString& Parameters)
{
	return true;
}

} //namespace UE::Insights::Automation
