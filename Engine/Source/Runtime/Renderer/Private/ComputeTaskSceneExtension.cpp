// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComputeTaskSceneExtension.h"
#include "ComputeSystemInterface.h"
#include "ComputeWorkerInterface.h"
#include "ScenePrivate.h"

IMPLEMENT_SCENE_EXTENSION(FComputeTaskSceneExtension);

FComputeTaskSceneExtension::FComputeTaskSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
{
	ComputeSystemInterface::CreateWorkers(&InScene, ComputeTaskWorkers);
}

FComputeTaskSceneExtension::~FComputeTaskSceneExtension()
{
	ComputeSystemInterface::DestroyWorkers(&Scene, ComputeTaskWorkers);
}

void FComputeTaskSceneExtension::GetComputeTaskWorkers(TArray<IComputeTaskWorker*>& OutWorkers) const
{
	OutWorkers = ComputeTaskWorkers;
}

bool FComputeTaskSceneExtension::HasComputeWork(FName ExecutionGroupName) const
{
	for (const IComputeTaskWorker* ComputeTaskWorker : ComputeTaskWorkers)
	{
		if (ComputeTaskWorker->HasWork(ExecutionGroupName))
		{
			return true;
		}
	}

	return false;
}

void FComputeTaskSceneExtension::SubmitComputeWork(FRDGBuilder& GraphBuilder, FName ExecutionGroupName) const
{
	const bool bIsEarlyAsyncComputeAllowed = ExecutionGroupName == ComputeTaskExecutionGroup::EndOfFrameUpdate && GraphBuilder.IsEarlyAsyncComputeEnabled();

	for (IComputeTaskWorker* ComputeTaskWorker : ComputeTaskWorkers)
	{
		if (!ComputeTaskWorker->HasWork(ExecutionGroupName))
		{
			continue;
		}

		FComputeContext Context
		{
			.GraphBuilder = GraphBuilder,
			.ExecutionGroupName = ExecutionGroupName,
			.FeatureLevel = Scene.GetFeatureLevel(),
			.Scene = &Scene,
			.bIsEarlyAsyncComputeAllowed = bIsEarlyAsyncComputeAllowed,
		};

		ComputeTaskWorker->SubmitWork(Context);
	}
}
