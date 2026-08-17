// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/MutableTaskGraph.h"

#include "Misc/Timeout.h"
#include "MuR/MutableRuntimeModule.h"
#include "MuR/MutableTrace.h"


constexpr LowLevelTasks::ETaskPriority TASKGRAPH_PRIORITY = LowLevelTasks::ETaskPriority::BackgroundHigh;

static TAutoConsoleVariable<float> CVarGameThreadTaskMaxTime(
	TEXT("mutable.GameThreadTaskMaxTime"),
	0.5f / 1000.0f, // 0.5ms
	TEXT("Max time Mutable can execute Game Thread Task each tick. A single task may take longer than the specified time."),
	ECVF_Scalability);


FMutableTaskGraph::~FMutableTaskGraph()
{
	// FManualPipe is a checked runtime error to destroy with tasks still in flight. Game Thread tasks are
	// only ever gated on Mutable Thread tasks or on events triggered by other Game Thread tasks, so waiting
	// for the former and then pumping drains everything that is left.
	WaitForMutableTasks();

	GameThreadPipe.PumpUntilIdle();
}


UE::Tasks::FTask FMutableTaskGraph::AddGameThreadTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& Prerequisites)
{
	return GameThreadPipe.Launch(DebugName, MoveTemp(TaskBody), Prerequisites);
}


UE::Tasks::FTask FMutableTaskGraph::AddMutableThreadTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& InPrerequisites)
{
	FScopeLock Lock(&CriticalSectionLastGenerationTask);
	
	TArray<UE::Tasks::FTask, TInlineAllocator<1>> Prerequisites = LastGenerationTask.IsValid() 
		? TArray<UE::Tasks::FTask, TInlineAllocator<1>>{ LastGenerationTask } 
		: TArray<UE::Tasks::FTask, TInlineAllocator<1>>{};

	Prerequisites.Append(InPrerequisites);
	
	LastGenerationTask = UE::Tasks::Launch(DebugName, Forward<TUniqueFunction<void()>>(TaskBody), Prerequisites, TASKGRAPH_PRIORITY);
	return LastGenerationTask;
}


UE::Tasks::FTask FMutableTaskGraph::AddImageStreamingTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& InPrerequisites)
{
	FScopeLock Lock(&CriticalSectionLastImageStreaming);
	
	TArray<UE::Tasks::FTask, TInlineAllocator<1>> Prerequisites = LastImageStreamingTask.IsValid() 
		? TArray<UE::Tasks::FTask, TInlineAllocator<1>>{ LastImageStreamingTask } 
		: TArray<UE::Tasks::FTask, TInlineAllocator<1>>{};

	Prerequisites.Append(InPrerequisites);
  
	LastImageStreamingTask = UE::Tasks::Launch(DebugName, Forward<TUniqueFunction<void()>>(TaskBody), Prerequisites, TASKGRAPH_PRIORITY);
	return LastImageStreamingTask;
}


UE::Tasks::FTask FMutableTaskGraph::AddMeshStreamingTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& InPrerequisites)
{
	FScopeLock Lock(&CriticalSectionLastMeshStreamingTask);
	
	TArray<UE::Tasks::FTask, TInlineAllocator<1>> Prerequisites = LastMeshStreamingTask.IsValid() 
		? TArray<UE::Tasks::FTask, TInlineAllocator<1>>{ LastMeshStreamingTask } 
		: TArray<UE::Tasks::FTask, TInlineAllocator<1>>{};

	Prerequisites.Append(InPrerequisites);
	
	LastMeshStreamingTask = UE::Tasks::Launch(DebugName, Forward<TUniqueFunction<void()>>(TaskBody), Prerequisites, TASKGRAPH_PRIORITY);
	return LastMeshStreamingTask;
}


void FMutableTaskGraph::WaitForMutableTasks()
{
	{
		FScopeLock Lock(&CriticalSectionLastGenerationTask);
		
		if (LastGenerationTask.IsValid())
		{
			LastGenerationTask.Wait();
			LastGenerationTask = {};
		}
	}
	
	{
		FScopeLock Lock(&CriticalSectionLastImageStreaming);

		if (LastImageStreamingTask.IsValid())
		{
			LastImageStreamingTask.Wait();
			LastImageStreamingTask = {};
		}
	}
	
	{
		FScopeLock Lock(&CriticalSectionLastMeshStreamingTask);

		if (LastMeshStreamingTask.IsValid())
		{
			LastMeshStreamingTask.Wait();
			LastMeshStreamingTask = {};
		}
	}
}


void FMutableTaskGraph::Tick()
{
	MUTABLE_CPUPROFILER_SCOPE(FMutableTaskGraph::Tick);
	check(IsInGameThread());

	// The budget is only checked between tasks, so a task that runs longer than it overshoots it.
	GameThreadPipe.Pump(UE::FTimeout(CVarGameThreadTaskMaxTime.GetValueOnGameThread()));
}


int32 FMutableTaskGraph::GetRemainingWork() const
{
	return !LastGenerationTask.IsCompleted() + !LastImageStreamingTask.IsCompleted() + !LastMeshStreamingTask.IsCompleted() + GameThreadPipe.HasWork();
}

