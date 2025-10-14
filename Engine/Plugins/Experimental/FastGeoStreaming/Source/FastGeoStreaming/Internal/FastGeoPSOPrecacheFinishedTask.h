// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoWeakElement.h"

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
struct FFastGeoPSOPrecacheFinishedTask
{
	explicit FFastGeoPSOPrecacheFinishedTask(FFastGeoComponent* InComponent, int32 InJobSetThatJustCompleted)
		: WeakComponent(InComponent)
		, JobSetThatJustCompleted(InJobSetThatJustCompleted)
	{
	}

	static TStatId GetStatId() { return TStatId(); }
	static ENamedThreads::Type GetDesiredThread() { return ENamedThreads::GameThread; }
	static ESubsequentsMode::Type GetSubsequentsMode() { return ESubsequentsMode::TrackSubsequents; }
	void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
	{
		if (FFastGeoComponent* Component = WeakComponent.Get())
		{
			// Validate that the component is still part of a streamed-in level
			if (Component->GetWorld())
			{
				Component->OnPrecacheFinished(JobSetThatJustCompleted);
			}
		}
	}

	FWeakFastGeoComponent WeakComponent;
	int32 JobSetThatJustCompleted;
};
#endif