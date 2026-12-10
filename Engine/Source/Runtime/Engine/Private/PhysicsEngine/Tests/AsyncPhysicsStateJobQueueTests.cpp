// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Physics/Tests/PhysicsTestHelpers.h"
#include "Physics/Experimental/PhysScene_AsyncPhysicsStateJobQueue.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Math/NumericLimits.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

// Test-only accessor granted friendship by FPhysScene_AsyncPhysicsStateJobQueue (guarded by
// WITH_DEV_AUTOMATION_TESTS). It drives the queue into each of the states RemoveJob must handle
// and reports the number of rooted objects tracked in RootCounts, so the tests can verify the
// roots acquired in OnPreExecute_GameThread are released on removal.
struct FAsyncPhysicsStateJobQueueTestHelper
{
	using FQueue = FPhysScene_AsyncPhysicsStateJobQueue;

	static int32 NumRooted(const FQueue& Queue)
	{
		return Queue.RootCounts.Num();
	}

	static void BeginDeferringNewJobs(FQueue& Queue)
	{
		Queue.BeginDeferringNewJobs();
	}

	static void EndDeferringNewJobs(FQueue& Queue)
	{
		Queue.EndDeferringNewJobs();
	}

	// Runs the pending jobs on the calling thread, moving them into CompletedJobs without draining
	// them. This reproduces, synchronously, the state the async worker task leaves behind.
	static void ExecutePendingJobs(FQueue& Queue)
	{
		Queue.ExecuteJobsAsync(TNumericLimits<double>::Max());
	}

	// Puts the first pending job into the executing state, matching the async worker's mid-execution
	// state: the job is still present in JobsToExecute while ExecutingJob is set to it.
	static void MarkFirstPendingJobExecuting(FQueue& Queue)
	{
		Queue.ExecutingJob = Queue.JobsToExecute[0];
	}
};

namespace
{
	// Minimal IAsyncPhysicsStateProcessor exposing a single UObject to be rooted for the duration
	// of a queued job. OnAsyncCreate/DestroyPhysicsState use the interface defaults (return true),
	// so a job "executes" to completion synchronously in these tests.
	class FMockAsyncPhysicsStateProcessor : public IAsyncPhysicsStateProcessor
	{
	public:
		explicit FMockAsyncPhysicsStateProcessor(UObject* InObject)
			: Object(InObject)
		{}

		virtual bool AllowsAsyncPhysicsStateCreation() const override { return true; }
		virtual bool AllowsAsyncPhysicsStateDestruction() const override { return true; }
		virtual UObject* GetAsyncPhysicsStateObject() const override { return Object; }

	private:
		UObject* Object = nullptr;
	};

	using EJobType = FPhysScene_AsyncPhysicsStateJobQueue::EJobType;
	using FHelper = FAsyncPhysicsStateJobQueueTestHelper;

	FPhysScene* GetTestPhysScene()
	{
		UWorld* World = FPhysicsTestHelpers::GetWorld();
		check(World);
		FPhysScene* PhysScene = World->GetPhysicsScene();
		check(PhysScene);
		return PhysScene;
	}
}

// RemoveJob identifies jobs by Processor+Type using temporaries whose RootedInputs set is empty
// (see FPhysScene_Chaos::RemoveAsyncPhysicsStateJobs). Each test verifies that OnPostExecute_GameThread
// runs against the stored job instance, releasing the roots it acquired, across every removal branch.

// JobsToExecute branch, create job.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncPhysicsStateJobQueueRemovePendingCreateJobTest, "System.Physics.AsyncPhysicsStateJobQueue.RemovePendingCreateJob", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncPhysicsStateJobQueueRemovePendingCreateJobTest::RunTest(const FString& Parameters)
{
	FPhysScene* PhysScene = GetTestPhysScene();

	TStrongObjectPtr<UObject> RootObject(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	FMockAsyncPhysicsStateProcessor Processor(RootObject.Get());

	FPhysScene_AsyncPhysicsStateJobQueue Queue(PhysScene);
	Queue.AddJob({ &Processor, EJobType::CreatePhysicsState });
	TestEqual(TEXT("One object rooted after AddJob"), FHelper::NumRooted(Queue), 1);

	// Mirror FPhysScene_Chaos::RemoveAsyncPhysicsStateJobs, which removes both job types.
	Queue.RemoveJob({ &Processor, EJobType::CreatePhysicsState });
	Queue.RemoveJob({ &Processor, EJobType::DestroyPhysicsState });

	TestEqual(TEXT("Roots released after removing pending create job"), FHelper::NumRooted(Queue), 0);
	TestTrue(TEXT("Queue is completed"), Queue.IsCompleted());
	return true;
}

// JobsToExecute branch, destroy job (routes through OnAsyncDestroyPhysicsStateBegin_GameThread).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncPhysicsStateJobQueueRemovePendingDestroyJobTest, "System.Physics.AsyncPhysicsStateJobQueue.RemovePendingDestroyJob", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncPhysicsStateJobQueueRemovePendingDestroyJobTest::RunTest(const FString& Parameters)
{
	FPhysScene* PhysScene = GetTestPhysScene();

	TStrongObjectPtr<UObject> RootObject(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	FMockAsyncPhysicsStateProcessor Processor(RootObject.Get());

	FPhysScene_AsyncPhysicsStateJobQueue Queue(PhysScene);
	Queue.AddJob({ &Processor, EJobType::DestroyPhysicsState });
	TestEqual(TEXT("One object rooted after AddJob"), FHelper::NumRooted(Queue), 1);

	Queue.RemoveJob({ &Processor, EJobType::CreatePhysicsState });
	Queue.RemoveJob({ &Processor, EJobType::DestroyPhysicsState });

	TestEqual(TEXT("Roots released after removing pending destroy job"), FHelper::NumRooted(Queue), 0);
	TestTrue(TEXT("Queue is completed"), Queue.IsCompleted());
	return true;
}

// DeferredJobs branch: the job is added while new jobs are deferred.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncPhysicsStateJobQueueRemoveDeferredJobTest, "System.Physics.AsyncPhysicsStateJobQueue.RemoveDeferredJob", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncPhysicsStateJobQueueRemoveDeferredJobTest::RunTest(const FString& Parameters)
{
	FPhysScene* PhysScene = GetTestPhysScene();

	TStrongObjectPtr<UObject> RootObject(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	FMockAsyncPhysicsStateProcessor Processor(RootObject.Get());

	FPhysScene_AsyncPhysicsStateJobQueue Queue(PhysScene);
	FHelper::BeginDeferringNewJobs(Queue);
	Queue.AddJob({ &Processor, EJobType::CreatePhysicsState });
	TestEqual(TEXT("One object rooted after AddJob"), FHelper::NumRooted(Queue), 1);

	Queue.RemoveJob({ &Processor, EJobType::CreatePhysicsState });
	Queue.RemoveJob({ &Processor, EJobType::DestroyPhysicsState });

	TestEqual(TEXT("Roots released after removing deferred job"), FHelper::NumRooted(Queue), 0);

	// Deferring must be balanced before the queue is destroyed (checked in the destructor).
	FHelper::EndDeferringNewJobs(Queue);
	TestTrue(TEXT("Queue is completed"), Queue.IsCompleted());
	return true;
}

// CompletedJobs branch: the job has already executed and moved to CompletedJobs before removal.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncPhysicsStateJobQueueRemoveCompletedJobTest, "System.Physics.AsyncPhysicsStateJobQueue.RemoveCompletedJob", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncPhysicsStateJobQueueRemoveCompletedJobTest::RunTest(const FString& Parameters)
{
	FPhysScene* PhysScene = GetTestPhysScene();

	TStrongObjectPtr<UObject> RootObject(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	FMockAsyncPhysicsStateProcessor Processor(RootObject.Get());

	FPhysScene_AsyncPhysicsStateJobQueue Queue(PhysScene);
	Queue.AddJob({ &Processor, EJobType::CreatePhysicsState });
	TestEqual(TEXT("One object rooted after AddJob"), FHelper::NumRooted(Queue), 1);

	// Execute the job synchronously so it lands in CompletedJobs (without the GameThread drain).
	FHelper::ExecutePendingJobs(Queue);

	Queue.RemoveJob({ &Processor, EJobType::CreatePhysicsState });
	Queue.RemoveJob({ &Processor, EJobType::DestroyPhysicsState });

	TestEqual(TEXT("Roots released after removing completed job"), FHelper::NumRooted(Queue), 0);
	TestTrue(TEXT("Queue is completed"), Queue.IsCompleted());
	return true;
}

// Executing-job branch: the job is being executed when removal is requested; RemoveJob must finish
// it and release its roots (also exercises the "finish executing it" sub-path).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAsyncPhysicsStateJobQueueRemoveExecutingJobTest, "System.Physics.AsyncPhysicsStateJobQueue.RemoveExecutingJob", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAsyncPhysicsStateJobQueueRemoveExecutingJobTest::RunTest(const FString& Parameters)
{
	FPhysScene* PhysScene = GetTestPhysScene();

	TStrongObjectPtr<UObject> RootObject(NewObject<UStaticMeshComponent>(GetTransientPackage()));
	FMockAsyncPhysicsStateProcessor Processor(RootObject.Get());

	FPhysScene_AsyncPhysicsStateJobQueue Queue(PhysScene);
	Queue.AddJob({ &Processor, EJobType::CreatePhysicsState });
	TestEqual(TEXT("One object rooted after AddJob"), FHelper::NumRooted(Queue), 1);

	// Put the job into the executing state (the async task is already complete, so RemoveJob will
	// finish executing the job itself on the GameThread).
	FHelper::MarkFirstPendingJobExecuting(Queue);

	Queue.RemoveJob({ &Processor, EJobType::CreatePhysicsState });
	Queue.RemoveJob({ &Processor, EJobType::DestroyPhysicsState });

	TestEqual(TEXT("Roots released after removing executing job"), FHelper::NumRooted(Queue), 0);
	TestTrue(TEXT("Queue is completed"), Queue.IsCompleted());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
