// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tasks/Task.h"
#include "Tasks/ManualPipe.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

#define UE_API MUTABLERUNTIME_API


class FMutableTaskGraph
{
public:
	UE_API ~FMutableTaskGraph();

	UE_API UE::Tasks::FTask AddGameThreadTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& Prerequisites = {});

	UE_API UE::Tasks::FTask AddMutableThreadTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& Prerequisites = {});
	
	UE_API UE::Tasks::FTask AddImageStreamingTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& Prerequisites = {});

	UE_API UE::Tasks::FTask AddMeshStreamingTask(const TCHAR* DebugName, TUniqueFunction<void()>&& TaskBody, const TArray<UE::Tasks::FTask>& Prerequisites = {});
	
	/** Wait for all Mutable Thread tasks. */
	UE_API void WaitForMutableTasks();

	UE_API void Tick();
	
	/** Returns the number of remaining tasks. */
	UE_API int32 GetRemainingWork() const;

private:
	/** Game Thread tasks that need to be executed. Pumped from Tick, never picked up by the scheduler workers. */
	UE::Tasks::FManualPipe GameThreadPipe { TEXT("MutableGameThreadTasks") };

	mutable FCriticalSection CriticalSectionLastGenerationTask;
	mutable FCriticalSection CriticalSectionLastImageStreaming;
	mutable FCriticalSection CriticalSectionLastMeshStreamingTask;

	UE::Tasks::FTask LastGenerationTask;
	UE::Tasks::FTask LastImageStreamingTask;
	UE::Tasks::FTask LastMeshStreamingTask;
};

#undef UE_API

