// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Insights/Tests/InsightsTestUtils.h"

namespace UE::Insights::Automation
{

	namespace TestNames
	{
		const FString& GetUnitTestBaseName()
		{
			static const FString UnitTestBaseName = UnitTests.GetData();
			return UnitTestBaseName;
		}
	} //namespace UE::Insights::Automation::TestNames

	//This test is a stub for Unreal Insights Automation Unit Tests.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceInsightsUnitTest, TestNames::GetUnitTestBaseName(), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

		bool FTraceInsightsUnitTest::RunTest(const FString& Parameters)
	{
		return true;
	}
} //namespace UE::Insights::Automation