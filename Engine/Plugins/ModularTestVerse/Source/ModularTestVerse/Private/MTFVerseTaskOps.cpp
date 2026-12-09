// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFVerseTaskOps.h"

#include "AutoRTFM.h"
#include "E2E/MTFOpMacros.h"
#include "Engine/World.h"
#include "VerseContentScope.h"
#include "VerseTask.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFVerseTaskOps)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, bool, StartVerseTask, const FMTFObjectHandle&, Component, FName, TaskName)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, bool, IsVerseTaskComplete)

MTF_DEFINE_SERVER_OPERATION(UMTFVerseTaskOps, FMTFVerseTaskResult, GetVerseTaskResult)

void UMTFVerseTaskOps::ReleaseContentScope()
{
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);

	// Deferred rather than dropped: letting the last reference go terminates inside the scope's destructor, which on a
	// GC purge runs the task-group teardown from a UObject destructor instead of the path every other owner uses.
	if (ContentScope.IsValid())
	{
		verse::FContentScopeGuard::ScheduleTerminateContentScope(MoveTemp(ContentScope).ToSharedRef());
		ContentScope.Reset();
	}
}

void UMTFVerseTaskOps::BeginDestroy()
{
	ReleaseContentScope();

	Super::BeginDestroy();
}

void UMTFVerseTaskOps::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UMTFVerseTaskOps* This = CastChecked<UMTFVerseTaskOps>(InThis);
	This->CurrentTask.AddReferencedObjects(Collector);
	if (This->CompletedResult.IsSet())
	{
		This->CompletedResult->TypedPayload.AddStructReferencedObjects(Collector);
	}
	Super::AddReferencedObjects(InThis, Collector);
}

#if WITH_AUTOMATION_WORKER

bool UMTFVerseTaskOps::StartVerseTask_Impl(const FMTFObjectHandle& Component, FName TaskName)
{
	UObject* ResolvedComponent = ResolveObjectInWorld<UObject>(Component);
	if (ResolvedComponent == nullptr)
	{
		return false;
	}

	// A transient guard terminates the scope when it pops, which cancels every task the scope owns and clears the timer a suspended task would resume on - so Sleep, Await and race can never complete. Keep the scope on the handler and push a plain guard only while the task is entered.
	// The outer has to outlive the task: drivers destroy the handler actor in teardown, and a dead outer makes the task suspend instead of resuming.
	UWorld* const TaskWorld = ResolvedComponent->GetWorld();
	UObject* const ScopeOuter = TaskWorld != nullptr ? static_cast<UObject*>(TaskWorld) : ResolvedComponent;

	// This handler outlives a single test, so a scope built for an outer the suite has since travelled away from would
	// hand the next task a dead one. A collected outer reads back null, which must not be allowed to match a null outer.
	const bool bScopeMatchesOuter = ContentScope.IsValid()
		&& ContentScope->ShouldExecuteCodeWithThisScope()
		&& ContentScope->GetWorldContext() != nullptr
		&& ContentScope->GetWorldContext() == ScopeOuter;

	if (!bScopeMatchesOuter)
	{
		ReleaseContentScope();
		ContentScope = verse::MakeContentScope(ScopeOuter);

		// Cached handlers survive travel; a retained task frame must not keep the departing world's content alive.
		// A worldless outer still runs in the handler's world, so that world's cleanup releases it.
		const TWeakObjectPtr<UWorld> CleanupWorld = TaskWorld != nullptr ? TaskWorld : GetHandlerWorld();
		FWorldDelegates::OnWorldCleanup.AddWeakLambda(this,
			[this, CleanupWorld](UWorld* World, bool /*bSessionEnded*/, bool /*bCleanupResources*/)
			{
				if (!ContentScope.IsValid() || World == nullptr || CleanupWorld.Get() != World)
				{
					return;
				}

				// A task that finished since the last poll keeps its result. bTaskStarted stays set so a wait still polling an
				// unfinished task ends with a failed result instead of running to its timeout.
				CaptureCompletedResult();

				// The typed payload can reference the departing world's content; the success flag and message stay readable.
				if (CompletedResult.IsSet())
				{
					CompletedResult->TypedPayload.Reset();
				}

				AutoRTFM::Transact([this]
				{
					CurrentTask = FVerseTask{};
					CurrentTaskName = NAME_None;
				});

				ReleaseContentScope();
			});
	}

	verse::FContentScopeGuard ScopeGuard(ContentScope.ToSharedRef());

	FVerseTask NewTask;
	if (!DispatchStart(ResolvedComponent, TaskName, NewTask))
	{
		return false;
	}

	AutoRTFM::Transact([this, &NewTask, &TaskName]
	{
		CurrentTask = NewTask;
		CurrentTaskName = TaskName;
		CompletedResult.Reset();
		bTaskStarted = true;
	});
	return true;
}

void UMTFVerseTaskOps::CaptureCompletedResult()
{
	if (!CurrentTask || !CurrentTask.Completed().IsSet())
	{
		return;
	}

	CompletedResult = MarshalResult(CurrentTask, CurrentTaskName);

	AutoRTFM::Transact([this]
	{
		CurrentTask = FVerseTask{};
	});
}

bool UMTFVerseTaskOps::IsVerseTaskComplete_Impl()
{
	if (!bTaskStarted)
	{
		return false;
	}

	CaptureCompletedResult();

	// A task released by world cleanup before it finished also counts as complete, with no result.
	return !CurrentTask;
}

FMTFVerseTaskResult UMTFVerseTaskOps::GetVerseTaskResult_Impl()
{
	if (!bTaskStarted)
	{
		return FMTFVerseTaskResult{};
	}

	CaptureCompletedResult();
	return CompletedResult.Get(FMTFVerseTaskResult{});
}

#endif // WITH_AUTOMATION_WORKER

bool UMTFVerseTaskOps::DispatchStart(UObject* /*Component*/, FName /*TaskName*/, FVerseTask& /*OutTask*/)
{
	return false;
}

FMTFVerseTaskResult UMTFVerseTaskOps::MarshalResult(const FVerseTask& /*Task*/, FName /*TaskName*/)
{
	return FMTFVerseTaskResult{};
}
