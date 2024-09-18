// Copyright Epic Games, Inc. All Rights Reserved.

#include "Physics/Experimental/PhysScene_AsyncPhysicsStateJobQueue.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/World.h"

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

	WaitForCompletion();
	
	for (FJobs& Jobs : PipedJobs)
	{
		if (Jobs->Remove(Job))
		{
			break;
		}
	}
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
	// Launch a new task in the pipe
	PipeTasks.Emplace(Pipe.Launch(UE_SOURCE_LOCATION, [this, NewJobs = NewJobs.Get()]() { NewJobs->Execute(); }, UE::Tasks::ETaskPriority::BackgroundHigh));
}

void FPhysScene_AsyncPhysicsStateJobQueue::WaitForCompletion()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncTaskQueue::WaitForCompletion);
	check(IsInGameThread());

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
		WaitForCompletion();
	}

	if (IsCompleted())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPhysScene_AsyncPhysicsStateJobQueue::OnCompleted);
		for (const FJobs& Jobs : PipedJobs)
		{
			Jobs->OnPostExecute_GameThread();
			
		}
		PipedJobs.Reset();
		PipeTasks.Reset();
		check(!PendingJobs.IsValid());
	}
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

void FPhysScene_AsyncPhysicsStateJobQueue::FJobSet::OnPostExecute_GameThread() const
{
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
				Component->OnAsyncCreatePhysicsStateDone_GameThread();
			}
			break;
		}
	}
}