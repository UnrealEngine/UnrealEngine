// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Async/Fundamental/Task.h"
#include "Components/ActorComponent.h"
#include "PhysicsInterfaceDeclaresCore.h"

class UActorComponent;

struct FPhysScene_AsyncPhysicsStateJobQueue
{
	FPhysScene_AsyncPhysicsStateJobQueue(FPhysScene* InPhysicScene);
	~FPhysScene_AsyncPhysicsStateJobQueue();

	enum class EJobType
	{
		CreatePhysicsState,
		DestroyPhysicsState
	};

	struct FJob
	{
		FJob(UActorComponent* InComponent, EJobType InType)
			: Component(InComponent)
			, Type(InType)
		{}

		bool IsValid() const { return ::IsValid(Component); }
		void Execute() const;
		void OnPreExecute_GameThread() const;
		void OnPostExecute_GameThread() const;

		inline bool operator == (const FJob& Other) const
		{
			return (Component == Other.Component) && (Type == Other.Type);
		}

		friend inline uint32 GetTypeHash(const FJob& InJob)
		{
			return GetTypeHash(TPair<UActorComponent*, EJobType>{InJob.Component, InJob.Type});
		}

		UActorComponent* Component;
		EJobType Type;
	};

	struct FJobSet
	{
		void Add(const FJob& Job)
		{
			Jobs.Add(Job);
		}

		int32 Remove(const FJob& Job)
		{
			return Jobs.Remove(Job);
		}

		bool IsEmpty() const
		{
			return Jobs.IsEmpty();
		}

		void OnPreExecute_GameThread() const;
		void Execute() const;
		void OnPostExecute_GameThread() const;

	private:
		TSet<FJob> Jobs;
	};

	void Tick();
	void AddJob(const FJob& Job);
	void RemoveJob(const FJob& Job);
	bool IsCompleted() const;

private:

	void Launch();
	void WaitForAsyncTasksExecution();
	bool AreAsyncTasksExecuted() const;
	void OnAsyncTasksExecuted();
	void OnUpdateLevelStreamingDone();
	void TriggerIsReadyToRunAsyncTasksEvent();

	FPhysScene* PhysScene;
	using FJobs = TUniquePtr<FJobSet>;
	FJobs PendingJobs;
	TArray<FJobs> PipedJobs;
	TArray<UE::Tasks::FTask> PipeTasks;
	TOptional<UE::Tasks::FTaskEvent> IsReadyToRunAsyncTasksEvent;
	UE::Tasks::FPipe Pipe{ TEXT("FPhysScene::AsyncCreatePhysicStateQueue") };
};