// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationHostedTestRefusesWhileATestIsCurrentTest, "System.Core.Automation.HostedTest.RefusesWhileATestIsCurrent", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationHostedTestRefusesWhileATestIsCurrentTest::RunTest(const FString& Parameters)
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	AddExpectedError(TEXT("already current"), EAutomationExpectedErrorFlags::Contains, 1);

	const bool bBegan = Framework.BeginHostedTest(TEXT("FAutomationHostedTestRefusesWhileATestIsCurrentTest"), TEXT("System.Core.Automation.HostedTest.Probe"));

	TestFalse(TEXT("BeginHostedTest refuses while a test is current"), bBegan);
	TestTrue(TEXT("The running test is still current"), Framework.GetCurrentTest() == this);
	TestFalse(TEXT("No hosted test is active"), Framework.IsHostedTestActive());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationHostedTestEndWithoutBeginTest, "System.Core.Automation.HostedTest.EndWithoutBeginChangesNothing", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationHostedTestEndWithoutBeginTest::RunTest(const FString& Parameters)
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	FFeedbackContext* const WarnBefore = GWarn;
	AddExpectedError(TEXT("no hosted test is active"), EAutomationExpectedErrorFlags::Contains, 1);

	FAutomationTestExecutionInfo Info;
	const bool bEnded = Framework.EndHostedTest(Info);

	TestFalse(TEXT("EndHostedTest refuses without a hosted test"), bEnded);
	TestTrue(TEXT("GWarn is unchanged"), GWarn == WarnBefore);
	TestTrue(TEXT("The running test is still current"), Framework.GetCurrentTest() == this);
	TestFalse(TEXT("No hosted test became active"), Framework.IsHostedTestActive());

	return true;
}

namespace UE::AutomationTest::HostedTest
{
	const TCHAR* const KeptPath = TEXT("System.Core.Automation.HostedTest.ForgetProbe.Kept");
	const TCHAR* const ForgottenPath = TEXT("System.Core.Automation.HostedTest.ForgetProbe.Forgotten");

	class FProbeExecutor : public IAutomationTestExecutor
	{
	public:
		virtual void GetTests(TArray<FAutomationTestInfo>& OutTests) const override
		{
			const EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
			OutTests.Emplace(KeptPath, KeptPath, KeptPath, Flags, 1);
			OutTests.Emplace(ForgottenPath, ForgottenPath, ForgottenPath, Flags, 1);
		}

		virtual void ExecuteTest(const FString& FullTestPath, FOnExecutorTestComplete OnComplete) override
		{
		}

		virtual void Cleanup() override
		{
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutomationHostedTestForgetExecutorTestPathsTest, "System.Core.Automation.HostedTest.ForgetExecutorTestPathsReroutesOnlyThosePaths", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAutomationHostedTestForgetExecutorTestPathsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AutomationTest::HostedTest;

	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	TSharedRef<IAutomationTestExecutor> Owner = MakeShared<FProbeExecutor>();
	TSharedRef<IAutomationTestExecutor> Stranger = MakeShared<FProbeExecutor>();
	Framework.RegisterExecutor(Owner);

	TestTrue(TEXT("The executor owns both paths once registered"), Framework.FindExecutorFor(KeptPath).IsValid() && Framework.FindExecutorFor(ForgottenPath).IsValid());

	Framework.ForgetExecutorTestPaths(Stranger, { FString(KeptPath) });

	TestTrue(TEXT("An executor cannot forget a path it does not own"), Framework.FindExecutorFor(KeptPath).IsValid());

	Framework.ForgetExecutorTestPaths(Owner, { FString(ForgottenPath) });

	TestFalse(TEXT("A forgotten path routes to no executor"), Framework.FindExecutorFor(ForgottenPath).IsValid());
	TestTrue(TEXT("The other path still routes to the executor"), Framework.FindExecutorFor(KeptPath).IsValid());

	Framework.ForgetExecutorTestPaths(Owner, { FString(KeptPath) });

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
