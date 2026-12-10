// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalysisServicePrivate.h"
#include "Misc/AutomationTest.h"
#include "Model/ContextSwitchesPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Insights::Automation
{

FString GetTraceServicesUnitTestBaseName();

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FContextSwitchesEnumerateTest, GetTraceServicesUnitTestBaseName() + TEXT("ContextSwitches.Enumerate"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FContextSwitchesEnumerateTest::RunTest(const FString& Parameters)
{
	using namespace TraceServices;

	constexpr uint32 ThreadId = 5;
	constexpr uint32 SystemThreadId = 1234;
	constexpr int32 NumSwitches = 10000; // more than two pages

	FAnalysisSession Session(0, TEXT("ContextSwitches"), TUniquePtr<UE::Trace::IInDataStream>());
	FContextSwitchesProvider Provider(Session);
	{
		FProviderEditScopeLock ProviderLock(Provider);
		Provider.AddThreadInfo(ThreadId, SystemThreadId);
		for (int32 Index = 0; Index < NumSwitches; ++Index)
		{
			Provider.AddTimingEvent(SystemThreadId, double(Index), double(Index) + 0.5, 0);
		}
	}

	auto Collect = [&Provider](double StartTime, double EndTime)
	{
		TArray<double> Starts;
		FProviderReadScopeLock ProviderLock(Provider);
		Provider.EnumerateContextSwitches(ThreadId, StartTime, EndTime, [&Starts](const FContextSwitch& ContextSwitch)
		{
			Starts.Add(ContextSwitch.Start);
			return EContextSwitchEnumerationResult::Continue;
		});
		return Starts;
	};

	TArray<double> Starts = Collect(0.0, double(NumSwitches));
	TestEqual(TEXT("All context switches are enumerated"), Starts.Num(), NumSwitches);
	TestTrue(TEXT("The first context switch of the thread is enumerated"), Starts.Num() > 0 && Starts[0] == 0.0);

	auto TestStarts = [this](const TCHAR* What, const TArray<double>& Actual, const TArray<double>& Expected)
	{
		TestTrue(FString::Printf(TEXT("%s (got %d, expected %d)"), What, Actual.Num(), Expected.Num()), Actual == Expected);
	};

	TestStarts(TEXT("A range inside the first page gives the overlapping context switches"), Collect(0.25, 2.25), { 0.0, 1.0, 2.0 });

	const double PageStart = 4096.0;
	TestStarts(TEXT("A range at the start of a later page gives its first context switch"), Collect(PageStart, PageStart + 1.25), { PageStart, PageStart + 1.0 });
	TestStarts(TEXT("A range across a page boundary gives the context switches on both pages"), Collect(PageStart - 0.75, PageStart + 0.25), { PageStart - 1.0, PageStart });

	return true;
}

} // namespace UE::Insights::Automation

#endif // WITH_DEV_AUTOMATION_TESTS
