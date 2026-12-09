// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FastGeoAsyncRenderStateJobQueue.h"
#include "FastGeoContainer.h"
#include "FastGeoWorldSubsystem.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "SceneInterface.h"
#include "UObject/StrongObjectPtr.h"

FFastGeoAsyncRenderStateJobQueue::FFastGeoAsyncRenderStateJobQueue(FSceneInterface* InScene)
	: Scene(InScene)
{
	OnAllLevelsChangedHandle = Scene->GetWorld()->OnAllLevelsChanged().AddLambda([this]() { OnUpdateLevelStreamingDone(); });
}

FFastGeoAsyncRenderStateJobQueue::~FFastGeoAsyncRenderStateJobQueue()
{
	Scene->GetWorld()->OnAllLevelsChanged().Remove(OnAllLevelsChangedHandle);
	Launch();
	WaitForAsyncTasksExecution();
	OnAsyncTasksExecuted();
	check(IsCompleted());
}

void FFastGeoAsyncRenderStateJobQueue::AddJob(const FJob& Job)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::AddJob);
	check(IsInGameThread());

	// Runs on the game thread, so garbage collection cannot free the container here and resolving without pinning is
	// enough. Get() also filters out a container already marked garbage, which has no render state work left worth
	// starting. Resolve before queueing so a rejected job is not left in the set: the Begin_GameThread callback below
	// is what pairs with OnPostExecute_GameThread, and neither runs for a job that was never queued.
	UFastGeoContainer* Container = Job.FastGeo.Get();
	if (!ensure(Container))
	{
		return;
	}

	if (!PendingJobs.IsValid())
	{
		PendingJobs = MakeUnique<FJobSet>();
	}
	PendingJobs->Add(Job);

	switch (Job.Type)
	{
	case EJobType::PrecachePSOs:
		Container->OnPrecachePSOsBegin_GameThread();
		break;
	case EJobType::CreateRenderState:
		Container->OnCreateRenderStateBegin_GameThread();
		break;
	case EJobType::DestroyRenderState:
		Container->OnDestroyRenderStateBegin_GameThread();
		break;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	case EJobType::DeferredCreateRenderState:
		Container->OnDeferredCreateRenderStateBegin_GameThread();
		break;
	case EJobType::RecreateRenderState:
		Container->OnRecreateRenderStateBegin_GameThread();
		break;
#endif
	}
}

void FFastGeoAsyncRenderStateJobQueue::OnAsyncTasksExecuted()
{
	check(AreAsyncTasksExecuted());
	for (const FJobs& Jobs : PipedJobs)
	{
		Jobs->OnPostExecute_GameThread();
	}
	PipedJobs.Reset();
	PipeTasks.Reset();
	IsReadyToRunAsyncTasksEvent.Reset();
}

bool FFastGeoAsyncRenderStateJobQueue::AreAsyncTasksExecuted() const
{
	return !PendingJobs.IsValid() && !Pipe.HasWork();
}

bool FFastGeoAsyncRenderStateJobQueue::IsCompleted() const
{
	return AreAsyncTasksExecuted() && PipedJobs.IsEmpty() && PipeTasks.IsEmpty();
}

void FFastGeoAsyncRenderStateJobQueue::Launch()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::Launch);
	check(IsInGameThread());

	if (!PendingJobs.IsValid() || PendingJobs->IsEmpty())
	{
		return;
	}

	// Move Jobs to the async queue
	FJobs& NewJobs = PipedJobs.Emplace_GetRef();
	NewJobs = MoveTemp(PendingJobs);
	if (!IsReadyToRunAsyncTasksEvent)
	{
		IsReadyToRunAsyncTasksEvent.Emplace(UE_SOURCE_LOCATION);
	}
	// Launch a new task in the pipe
	PipeTasks.Emplace(Pipe.Launch(UE_SOURCE_LOCATION, [this, NewJobs = NewJobs.Get()]() { NewJobs->Execute(); }, *IsReadyToRunAsyncTasksEvent, UE::Tasks::ETaskPriority::BackgroundHigh));
	++NumGatedPipeTasks;
}

void FFastGeoAsyncRenderStateJobQueue::OnUpdateLevelStreamingDone()
{
	TriggerIsReadyToRunAsyncTasksEvent();
}

void FFastGeoAsyncRenderStateJobQueue::TriggerIsReadyToRunAsyncTasksEvent()
{
	if (IsReadyToRunAsyncTasksEvent)
	{
		IsReadyToRunAsyncTasksEvent->Trigger();
		IsReadyToRunAsyncTasksEvent.Reset();
		NumGatedPipeTasks = 0;
	}
}

void FFastGeoAsyncRenderStateJobQueue::WaitForAsyncTasksExecution()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::WaitForAsyncTasksExecution);
	check(IsInGameThread());

	TriggerIsReadyToRunAsyncTasksEvent();
	UE::Tasks::Wait(PipeTasks);
}

void FFastGeoAsyncRenderStateJobQueue::WaitForReleasedAsyncTasksExecution()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::WaitForReleasedAsyncTasksExecution);
	check(IsInGameThread());
	check(NumGatedPipeTasks <= PipeTasks.Num());

	// Gated tasks have not started and only the game thread can release them, so they are left gated.
	if (NumGatedPipeTasks < PipeTasks.Num())
	{
		UE::Tasks::Wait(MakeArrayView(PipeTasks).LeftChop(NumGatedPipeTasks));
	}
}

void FFastGeoAsyncRenderStateJobQueue::Tick(bool bForceWaitCompletion)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::Tick);
	check(IsInGameThread());

	// Flush all queued jobs
	Launch();

#if WITH_EDITOR
	// In non-game worlds make sure event is triggered as OnUpdateLevelStreamingDone isn't called
	if (!Scene->GetWorld()->IsGameWorld())
	{
		TriggerIsReadyToRunAsyncTasksEvent();
	}
#endif

	// Wait for tasks if the world is inside a blocking load
	if (bForceWaitCompletion || Scene->GetWorld()->GetSubsystem<UFastGeoWorldSubsystem>()->IsWaitingForCompletion())
	{
		WaitForAsyncTasksExecution();
	}

	// Process completed tasks
	check(PipeTasks.Num() == PipedJobs.Num());
	for (int i = 0; i < PipeTasks.Num();)
	{
		if (PipeTasks[i].IsCompleted())
		{
			PipedJobs[i]->OnPostExecute_GameThread();
			PipeTasks.RemoveAt(i, EAllowShrinking::No);
			PipedJobs.RemoveAt(i, EAllowShrinking::No);
		}
		else
		{
			++i;
		}
	}
}

void FFastGeoAsyncRenderStateJobQueue::FJobSet::Execute() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::ExecuteJobs);
	for (const FJob& Job : Jobs)
	{
		Job.Execute();
	}
}

void FFastGeoAsyncRenderStateJobQueue::FJobSet::OnPostExecute_GameThread() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::OnPostExecute_GameThread);
	for (const FJob& Job : Jobs)
	{
		Job.OnPostExecute_GameThread();
	}
}

void FFastGeoAsyncRenderStateJobQueue::FJob::Execute() const
{
	// Runs on a pipe worker. Pin rather than only resolving: the container must stay alive for the
	// whole call, not merely be non-null on entry. Pin acquires the garbage collection lock, so this
	// worker can block until an in-progress reachability pass completes, and the ref-count it then
	// takes makes the container a garbage collection root until this scope ends. Resolves to null for
	// a container that has been collected or marked garbage, in which case the concurrent work is
	// skipped -- nothing consumes its results anymore.
	TStrongObjectPtr<UFastGeoContainer> PinnedFastGeo = FastGeo.Pin();
	if (UFastGeoContainer* Container = PinnedFastGeo.Get())
	{
		switch (Type)
		{
		case EJobType::PrecachePSOs:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::PrecachePSOs);
			Container->OnPrecachePSOs_Concurrent();
		}
		break;
		case EJobType::CreateRenderState:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::CreateRenderState);
			Container->OnCreateRenderState_Concurrent();
		}
		break;
		case EJobType::DestroyRenderState:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::DestroyRenderState);
			Container->OnDestroyRenderState_Concurrent();
		}
		break;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
		case EJobType::DeferredCreateRenderState:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::DeferredCreateRenderState);
			Container->OnDeferredCreateRenderState_Concurrent();
		}
		break;
		case EJobType::RecreateRenderState:
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoAsyncRenderStateJobQueue::RecreateRenderState);
			Container->OnRecreateRenderState_Concurrent();
		}
		break;
#endif
		}
	}
}

void FFastGeoAsyncRenderStateJobQueue::FJob::OnPostExecute_GameThread() const
{
	// Garbage collection runs on the game thread, so it cannot free the container while this call is
	// in progress. Resolving is enough here -- no pin needed.
	if (UFastGeoContainer* Container = FastGeo.Get())
	{
		switch (Type)
		{
		case EJobType::PrecachePSOs:
			Container->OnPrecachePSOsEnd_GameThread();
			break;
		case EJobType::CreateRenderState:
			Container->OnCreateRenderStateEnd_GameThread();
			break;
		case EJobType::DestroyRenderState:
			Container->OnDestroyRenderStateEnd_GameThread();
			break;
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
		case EJobType::DeferredCreateRenderState:
			Container->OnDeferredCreateRenderStateEnd_GameThread();
			break;
		case EJobType::RecreateRenderState:
			Container->OnRecreateRenderStateEnd_GameThread();
			break;
#endif
		}
	}
}
