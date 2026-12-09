// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "NNERuntimeRunSync.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <atomic>

// Only native model objects cross the worker boundary. Asset access and publication stay on the game thread.
struct FMHTechModelLoad
{
	using FInstance = TSharedPtr<UE::NNE::IModelInstanceRunSync>;
	TArray<TFunction<FInstance()>> Factories;
	TArray<FInstance> Instances;
	FString Backend;
	std::atomic<bool> bCancelled{ false };
	bool bGPU = false;

	bool CreateInstances()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(MetaHuman_CreateTrackerInstances);
		Instances.Reset();
		for (const TFunction<FInstance()>& Factory : Factories)
		{
			if (bCancelled.load())
			{
				Instances.Reset();
				return false;
			}
			FInstance Instance = Factory();
			if (!Instance || bCancelled.load())
			{
				Instances.Reset();
				return false;
			}
			Instances.Add(MoveTemp(Instance));
		}
		return !Instances.IsEmpty();
	}
};
