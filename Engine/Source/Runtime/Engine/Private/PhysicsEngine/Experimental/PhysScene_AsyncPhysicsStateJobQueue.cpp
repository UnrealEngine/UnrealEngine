// Copyright Epic Games, Inc. All Rights Reserved.

#include "Physics/Experimental/PhysScene_AsyncPhysicsStateJobQueue.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/World.h"

FPhysScene_AsyncPhysicsStateJobQueue::FPhysScene_AsyncPhysicsStateJobQueue(FPhysScene* InPhysicScene)
	: PhysScene(InPhysicScene)
{
	PhysScene->GetOwningWorld()->OnAllLevelsChanged().AddRaw(this, &FPhysScene_AsyncPhysicsStateJobQueue::OnUpdateLevelStreamingDone);
}

FPhysScene_AsyncPhysicsStateJobQueue::~FPhysScene_AsyncPhysicsStateJobQueue()
{
	PhysScene->GetOwningWorld()->OnAllLevelsChanged().RemoveAll(this);
	Launch();
	WaitForAsyncTasksExecution();
	OnAsyncTasksExecuted();
	check(IsCompleted());
}

void FPhysScene_AsyncPhysicsStateJobQueue::AddJob(const FJob& Job)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::AddJob);
	check(IsInGameThread());

	if (!PendingJobs.IsValid())
	{
		PendingJobs = MakeUnique<FJobSet>();
	}
	PendingJobs->Add(Job);
}

void FPhysScene_AsyncPhysicsStateJobQueue::RemoveJob(const FJob& Job)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::RemoveJob);
	check(IsInGameThread());
	check(Job.IsValid());

	if (PendingJobs.IsValid() && PendingJobs->Remove(Job))
	{
		return;
	}

	WaitForAsyncTasksExecution();
	
	for (FJobs& Jobs : PipedJobs)
	{
		if (Jobs->Remove(Job))
		{
			Job.OnPostExecute_GameThread();
			break;
		}
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::OnAsyncTasksExecuted()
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

bool FPhysScene_AsyncPhysicsStateJobQueue::AreAsyncTasksExecuted() const
{
	return !PendingJobs.IsValid() && !Pipe.HasWork();
}

bool FPhysScene_AsyncPhysicsStateJobQueue::IsCompleted() const
{ 
	if (!PendingJobs.IsValid() && PipedJobs.IsEmpty() && PipeTasks.IsEmpty())
	{
		check(AreAsyncTasksExecuted());
		return true;
	}
	return false;
}

void FPhysScene_AsyncPhysicsStateJobQueue::Launch()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::Launch);
	check(IsInGameThread());

	if (!PendingJobs.IsValid() || PendingJobs->IsEmpty())
	{
		return;
	}

	PendingJobs->OnPreExecute_GameThread();

	// Move Jobs to the async queue
	FJobs& NewJobs = PipedJobs.Emplace_GetRef();
	NewJobs = MoveTemp(PendingJobs);
	if (!IsReadyToRunAsyncTasksEvent)
	{
		IsReadyToRunAsyncTasksEvent.Emplace(UE_SOURCE_LOCATION);
	}
	// Launch a new task in the pipe
	PipeTasks.Emplace(Pipe.Launch(UE_SOURCE_LOCATION, [this, NewJobs = NewJobs.Get()]() { NewJobs->Execute(); }, *IsReadyToRunAsyncTasksEvent, UE::Tasks::ETaskPriority::BackgroundHigh));
}

void FPhysScene_AsyncPhysicsStateJobQueue::OnUpdateLevelStreamingDone()
{
	TriggerIsReadyToRunAsyncTasksEvent();
	
}

void FPhysScene_AsyncPhysicsStateJobQueue::TriggerIsReadyToRunAsyncTasksEvent()
{
	if (IsReadyToRunAsyncTasksEvent)
	{
		IsReadyToRunAsyncTasksEvent->Trigger();
		IsReadyToRunAsyncTasksEvent.Reset();
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::WaitForAsyncTasksExecution()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncTaskQueue::WaitForAsyncTasksExecution);
	check(IsInGameThread());

	TriggerIsReadyToRunAsyncTasksEvent();
	UE::Tasks::Wait(PipeTasks);
}

void FPhysScene_AsyncPhysicsStateJobQueue::Tick()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::Tick);
	check(IsInGameThread());

	// Flush all queued jobs
	Launch();

	// Wait for tasks if the world is inside a blocking load
	if (PhysScene->GetOwningWorld()->GetIsInBlockTillLevelStreamingCompleted())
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

#if DO_CHECK
	if (AreAsyncTasksExecuted())
	{
		check(PipeTasks.IsEmpty());
		check(PipedJobs.IsEmpty());
		check(!IsReadyToRunAsyncTasksEvent.IsSet());
	}
#endif
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJobSet::Execute() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::ExecuteJobs);
	for (const FJob& Job : Jobs)
	{
		Job.Execute();
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJobSet::OnPreExecute_GameThread() const
{
	// Pre-pass to make sure physics meshes are created
	{
		TSet<UBodySetup*> UniqueBodySetups;
		for (const FJob& Job : Jobs)
		{
			if (Job.Type == EJobType::CreatePhysicsState)
			{
				UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Job.Component);
				UBodySetup* BodySetup = PrimitiveComponent ? PrimitiveComponent->GetBodySetup() : nullptr;
				if (BodySetup && !BodySetup->bCreatedPhysicsMeshes)
				{
					UniqueBodySetups.Add(BodySetup);
				}
			}
		}
		if (UniqueBodySetups.Num())
		{
			TArray<UBodySetup*> BodySetups = UniqueBodySetups.Array();
			ParallelFor(TEXT("CreatePhysicsMeshes.PF"), BodySetups.Num(), 1, [this, &BodySetups](int32 Index) { BodySetups[Index]->CreatePhysicsMeshes(); });
		}
	}

	for (const FJob& Job : Jobs)
	{
		Job.OnPreExecute_GameThread();
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJob::OnPreExecute_GameThread() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::OnPreExecute_GameThread);
	switch (Type)
	{
		case EJobType::DestroyPhysicsState:
		{
			Component->OnAsyncDestroyPhysicsStateBegin_GameThread();
		}
		break;
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJobSet::OnPostExecute_GameThread() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::OnPostExecute_GameThread);
	for (const FJob& Job : Jobs)
	{
		Job.OnPostExecute_GameThread();
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJob::Execute() const
{
	if (const bool bPendingKill = Component->GetOwner() && !::IsValid(Component->GetOwner()); !bPendingKill)
	{
		switch (Type)
		{
			case EJobType::CreatePhysicsState:
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::CreatePhysicsState);
				Component->OnAsyncCreatePhysicsState();
			}
			break;
			case EJobType::DestroyPhysicsState:
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::DestroyPhysicsState);
				Component->OnAsyncDestroyPhysicsState();
			}
			break;
		}
	}
}

void FPhysScene_AsyncPhysicsStateJobQueue::FJob::OnPostExecute_GameThread() const
{
	if (const bool bPendingKill = Component->GetOwner() && !::IsValid(Component->GetOwner()); !bPendingKill)
	{
		switch (Type)
		{
			case EJobType::CreatePhysicsState:
			{
				Component->OnAsyncCreatePhysicsStateEnd_GameThread();
			}
			break;
			case EJobType::DestroyPhysicsState:
			{
				Component->OnAsyncDestroyPhysicsStateEnd_GameThread();
			}
			break;
		}
	}
}