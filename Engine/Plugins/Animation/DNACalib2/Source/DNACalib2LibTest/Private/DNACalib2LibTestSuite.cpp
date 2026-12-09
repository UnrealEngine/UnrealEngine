// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "DNACalib2LibTest.h"
#include "gtest/gtest.h"
#include "Misc/AutomationTest.h"

class FDNACalib2TestPrinter
	: public ::testing::EmptyTestEventListener
{
	virtual void OnTestStart(const ::testing::TestInfo& InTestInfo) override
	{
		UE_LOGF(LogDNACalib2LibTest, Verbose, "Test %s.%s Starting", InTestInfo.test_suite_name(), InTestInfo.name());
	}

	virtual void OnTestPartResult(const ::testing::TestPartResult& InTestPartResult) override
	{
		if (InTestPartResult.failed())
		{
			UE_LOGF(LogDNACalib2LibTest, Error, "FAILED in %s:%d\n%s", InTestPartResult.file_name(), InTestPartResult.line_number(), InTestPartResult.summary());
		}
		else
		{
			UE_LOGF(LogDNACalib2LibTest, Verbose, "Succeeded in %s:%d\n%s", InTestPartResult.file_name(), InTestPartResult.line_number(), InTestPartResult.summary());
		}
	}

	virtual void OnTestEnd(const ::testing::TestInfo& InTestInfo) override
	{
		UE_LOGF(LogDNACalib2LibTest, Verbose, "Test %s.%s Ending", InTestInfo.test_suite_name(), InTestInfo.name());
	}
};

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FDNACalib2LibTestSuite, "DNACalib2Lib", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FDNACalib2LibTestSuite::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	::testing::InitGoogleTest();

	const ::testing::UnitTest* Instance = ::testing::UnitTest::GetInstance();
	for (int32 TestSuiteIndex = 0; TestSuiteIndex < Instance->total_test_suite_count(); ++TestSuiteIndex)
	{
		const ::testing::TestSuite* TestSuite = Instance->GetTestSuite(TestSuiteIndex);
		const FString TestCaseName = FString::Format(TEXT("{0}"), { TestSuite->name() });
		OutBeautifiedNames.Add(TestCaseName);
	}

	OutTestCommands = OutBeautifiedNames;
}

bool FDNACalib2LibTestSuite::RunTest(const FString& Parameters)
{
	::testing::TestEventListeners& Listeners = ::testing::UnitTest::GetInstance()->listeners();

	FDNACalib2TestPrinter TestPrinter;
	Listeners.Append(&TestPrinter);

	const FString Filter = FString::Format(TEXT("{0}*"), { Parameters });
	const TArray<ANSICHAR> TestFilter{ TCHAR_TO_ANSI(*Filter), Filter.Len() + 1 };
	::testing::GTEST_FLAG(filter) = TestFilter.GetData();

	TestTrue("DNACalib2Lib Tests", RUN_ALL_TESTS() == 0);

	Listeners.Release(&TestPrinter);

	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
