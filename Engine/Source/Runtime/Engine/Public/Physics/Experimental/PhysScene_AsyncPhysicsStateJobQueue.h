// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Async/Fundamental/Task.h"
#include "UObject/Object.h"
#include "PhysicsInterfaceDeclaresCore.h"
#include "Physics/Experimental/AsyncPhysicsStateProcessorInterface.h"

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
		FJob(IAsyncPhysicsStateProcessor* InProcessor, EJobType InType)
			: Processor(InProcessor)
			, Type(InType)
		{}

		bool IsValid() const
		{
			return Processor && ::IsValid(Processor->GetAsyncPhysicsStateObject());
		}
		void Execute() const;
		void OnPreExecute_GameThread() const;
		void OnPostExecute_GameThread() const;

		inline bool operator == (const FJob& Other) const
		{
			return (Processor == Other.Processor) && (Type == Other.Type);
		}

		friend inline uint32 GetTypeHash(const FJob& InJob)
		{
			return GetTypeHash(TPair<IAsyncPhysicsStateProcessor*, EJobType>{InJob.Processor, InJob.Type});
		}

		IAsyncPhysicsStateProcessor* Processor;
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

	void Tick(bool bWaitForCompletion = false);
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