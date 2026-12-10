// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnalysisServicePrivate.h"
#include "Misc/AutomationTest.h"
#include "Model/CountersPrivate.h"
#include "Model/FramesPrivate.h"
#include "Model/TasksProfilerPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Insights::Automation
{
FString GetTraceServicesUnitTestBaseName();
}

namespace TraceServices
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// Tasks: waiting for tasks
//
// The tests below pass WaitingStarted / WaitingFinished events (TaskTrace::FWaitingScope) to the tasks provider and check the
// waits that the UI gets with TryGetWaiting (the "Waiting for tasks" tooltip of a CPU timer and the task relations in the Tasks view).
////////////////////////////////////////////////////////////////////////////////////////////////////

namespace TasksProviderTestHelpers
{
	constexpr uint32 WaitingThreadId = 1;
	constexpr uint32 OtherThreadId = 2;

	// CPU timers that TryGetWaiting matches to waits. Their CPU scope starts right after the waiting scope.
	const TCHAR* const RenderFenceWaitTimerName = TEXT("GameThreadWaitForTask");
	const TCHAR* const TasksWaitTimerName = TEXT("Tasks::Wait");

	// Time between the start of a waiting scope and the start of the CPU scope of the timer, in seconds.
	constexpr double TimerStartDelay = 0.1;

	// An analysis session with a tasks provider. FTasksProvider gets the counter provider from the session.
	struct FTasksProviderTestSession
	{
		FTasksProviderTestSession()
			: Session(0, TEXT("TasksProviderTest"), TUniquePtr<UE::Trace::IInDataStream>())
		{
			FAnalysisSessionEditScope EditScope(Session);

			TSharedPtr<FFrameProvider> FrameProvider = MakeShared<FFrameProvider>(Session);
			Session.AddProvider(GetFrameProviderName(), FrameProvider);

			TSharedPtr<FCounterProvider> CounterProvider = MakeShared<FCounterProvider>(Session, *FrameProvider);
			Session.AddProvider(GetCounterProviderName(), CounterProvider, CounterProvider);

			Provider = MakeUnique<FTasksProvider>(Session);
		}

		FAnalysisSession Session;
		TUniquePtr<FTasksProvider> Provider; // destroyed before the session
	};

	// Checks the wait that TryGetWaiting finds for a timer that starts TimerStartDelay after ExpectedStartedTimestamp.
	static void TestWaiting(FAutomationTestBase& Test, const FTasksProvider& Provider, const TCHAR* What, const TCHAR* TimerName, uint32 ThreadId,
		TaskTrace::FId ExpectedTaskId, double ExpectedStartedTimestamp, double ExpectedFinishedTimestamp)
	{
		const FWaitingForTasks* Waiting = Provider.TryGetWaiting(TimerName, ThreadId, ExpectedStartedTimestamp + TimerStartDelay);
		if (!Test.TestNotNull(*FString::Printf(TEXT("%s: wait found"), What), Waiting))
		{
			return;
		}

		if (Test.TestEqual(*FString::Printf(TEXT("%s: number of waited tasks"), What), Waiting->Tasks.Num(), 1))
		{
			Test.TestEqual(*FString::Printf(TEXT("%s: waited task"), What), int64(Waiting->Tasks[0]), int64(ExpectedTaskId));
		}
		Test.TestEqual(*FString::Printf(TEXT("%s: started waiting"), What), Waiting->StartedTimestamp, ExpectedStartedTimestamp);
		Test.TestEqual(*FString::Printf(TEXT("%s: finished waiting"), What), Waiting->FinishedTimestamp, ExpectedFinishedTimestamp);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Nested waits
//
// GameThreadWaitForTask runs game thread tasks while it waits for a render command fence, and these tasks can wait for other
// tasks (ex. Tasks::Wait). A WaitingFinished event has no wait id: it finishes the innermost unfinished wait of its thread.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTasksNestedWaitingTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Tasks.NestedWaiting"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FTasksNestedWaitingTest::RunTest(const FString& Parameters)
{
	using namespace TasksProviderTestHelpers;

	FTasksProviderTestSession TestSession;
	FTasksProvider& Provider = *TestSession.Provider;
	{
		FAnalysisSessionEditScope EditScope(TestSession.Session);

		Provider.WaitingStarted({ 10 }, 1.0, WaitingThreadId); // render fence wait
		Provider.WaitingStarted({ 20 }, 2.0, WaitingThreadId); // a task executed during the render fence wait waits for another task
		Provider.WaitingStarted({ 90 }, 2.5, OtherThreadId);   // another thread waits at the same time
		Provider.WaitingFinished(3.0, WaitingThreadId);
		Provider.WaitingFinished(3.5, OtherThreadId);
		Provider.WaitingFinished(4.0, WaitingThreadId);

		Provider.WaitingStarted({ 30 }, 5.0, WaitingThreadId); // a later wait, not nested
		Provider.WaitingFinished(6.0, WaitingThreadId);
	}

	FAnalysisSessionReadScope ReadScope(TestSession.Session);

	TestWaiting(*this, Provider, TEXT("Outer wait"), RenderFenceWaitTimerName, WaitingThreadId, 10, 1.0, 4.0);
	TestWaiting(*this, Provider, TEXT("Nested wait"), TasksWaitTimerName, WaitingThreadId, 20, 2.0, 3.0);
	TestWaiting(*this, Provider, TEXT("Wait on another thread"), TasksWaitTimerName, OtherThreadId, 90, 2.5, 3.5);
	TestWaiting(*this, Provider, TEXT("Wait after the nested waits"), RenderFenceWaitTimerName, WaitingThreadId, 30, 5.0, 6.0);

	TestNull(TEXT("No wait after the last wait finished"), Provider.TryGetWaiting(RenderFenceWaitTimerName, WaitingThreadId, 7.0));

	return !HasAnyErrors();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// WaitingFinished event without a WaitingStarted event
//
// FWaitingScope checks the task channel when the wait starts and again when it finishes. If the channel is enabled while a thread
// waits, the trace has the WaitingFinished event of this wait, but not its WaitingStarted event. This WaitingFinished event must
// not finish another wait.
////////////////////////////////////////////////////////////////////////////////////////////////////

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTasksUnmatchedWaitingFinishedTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Tasks.UnmatchedWaitingFinished"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FTasksUnmatchedWaitingFinishedTest::RunTest(const FString& Parameters)
{
	using namespace TasksProviderTestHelpers;

	FTasksProviderTestSession TestSession;
	FTasksProvider& Provider = *TestSession.Provider;
	{
		FAnalysisSessionEditScope EditScope(TestSession.Session);

		// WaitingThreadId was already waiting (ex. in GameThreadWaitForTask) when the channel was enabled, and a task executed during
		// this wait waits for task 10.
		Provider.WaitingFinished(0.5, OtherThreadId); // the first event of a thread
		Provider.WaitingStarted({ 10 }, 1.0, WaitingThreadId);
		Provider.WaitingFinished(2.0, WaitingThreadId);
		Provider.WaitingFinished(3.0, WaitingThreadId); // finishes the wait that started before the channel was enabled
	}

	FAnalysisSessionReadScope ReadScope(TestSession.Session);

	TestWaiting(*this, Provider, TEXT("Traced wait"), TasksWaitTimerName, WaitingThreadId, 10, 1.0, 2.0);
	TestNull(TEXT("No wait on a thread with only a WaitingFinished event"), Provider.TryGetWaiting(TasksWaitTimerName, OtherThreadId, 1.0));

	return !HasAnyErrors();
}

} // namespace TraceServices

#endif // WITH_DEV_AUTOMATION_TESTS
