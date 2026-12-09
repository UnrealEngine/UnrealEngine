// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"

namespace UE::Mutable::Private::PipeTaskCompletionTests
{
/** Verifies that a piped task reports completion, releasing the tasks that wait on it, before it leaves its pipe. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPipeTaskCompletesBeforeLeavingPipeTest,
	"System.Plugins.Mutable.CodeGenerator.PipeTaskCompletesBeforeLeavingPipe", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPipeTaskCompletesBeforeLeavingPipeTest::RunTest(const FString& Parameters)
{
	UE::Tasks::FPipe Pipe(TEXT("MutablePipeTaskCompletionTestPipe"));

	// Holds the piped task back until the subsequent is registered on it.
	UE::Tasks::FTaskEvent Gate(TEXT("MutablePipeTaskCompletionTestGate"));
	const UE::Tasks::FTask PipedTask = Pipe.Launch(TEXT("MutablePipeTaskCompletionTestPipedTask"), []() -> void {}, UE::Tasks::Prerequisites(Gate));

	bool bPipedTaskWasCompleted = false;
	bool bPipeHadWork = false;

	// Inline runs inside the piped task's completion, between "completed" and "left the pipe", so the window is observed every run.
	const UE::Tasks::FTask Subsequent = UE::Tasks::Launch(TEXT("MutablePipeTaskCompletionTestSubsequent"),
		[PipedTask, &Pipe, &bPipedTaskWasCompleted, &bPipeHadWork]() -> void
		{
			bPipedTaskWasCompleted = PipedTask.IsCompleted();
			bPipeHadWork = Pipe.HasWork();
		},
		UE::Tasks::Prerequisites(PipedTask), UE::Tasks::ETaskPriority::Normal, UE::Tasks::EExtendedTaskPriority::Inline);

	Gate.Trigger();
	Subsequent.Wait();

	TestTrue(TEXT("The piped task reports completion to the tasks that depend on it"), bPipedTaskWasCompleted);
	TestTrue(TEXT("The pipe still has work once the piped task reports completion"), bPipeHadWork);

	// The piped task may still be leaving the pipe on another thread; destroying the pipe now would race with it.
	const bool bPipeEmptied = Pipe.WaitUntilEmpty();
	TestTrue(TEXT("The pipe empties"), bPipeEmptied);

	const bool bPipeHasWorkAfterWait = Pipe.HasWork();
	TestFalse(TEXT("The pipe has no work after WaitUntilEmpty"), bPipeHasWorkAfterWait);

	return true;
}
}

#endif // WITH_DEV_AUTOMATION_TESTS
