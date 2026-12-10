// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComputeFramework/ComputeSystem.h"

#include "ComputeFramework/ComputeGraphWorker.h"
#include "ComputeFramework/ComputeViewExtension.h"
#include "Misc/ScopeLock.h"

void FComputeFrameworkSystem::CreateWorkers(FSceneInterface const* InScene, TArray<IComputeTaskWorker*>& OutWorkers)
{
	FComputeGraphTaskWorker* ComputeWorker = new FComputeGraphTaskWorker();
	OutWorkers.Add(ComputeWorker);

	TSharedPtr<FComputeViewExtension, ESPMode::ThreadSafe> ViewExtension;
	if (UWorld* World = InScene->GetWorld())
	{
		ViewExtension = FSceneViewExtensions::NewExtension<FComputeViewExtension>(World);
	}

	FScopeLock Lock(&WorkersLock);
	ComputeWorkers.Add(InScene, ComputeWorker);
	if (ViewExtension.IsValid())
	{
		ViewExtensions.Add(InScene, MoveTemp(ViewExtension));
	}
}

void FComputeFrameworkSystem::DestroyWorkers(FSceneInterface const* InScene, TArray<IComputeTaskWorker*>& InOutWorkers)
{
	// Declare before the lock to release the extension after unlocking.
	TSharedPtr<FComputeViewExtension, ESPMode::ThreadSafe> RemovedViewExtension;

	FScopeLock Lock(&WorkersLock);
	FComputeGraphTaskWorker** Found = ComputeWorkers.Find(InScene);
	if (Found != nullptr)
	{
		int32 ArrayIndex = InOutWorkers.Find(*Found);
		if (ArrayIndex != INDEX_NONE)
		{
			InOutWorkers.RemoveAtSwap(ArrayIndex, EAllowShrinking::No);
		}

		ComputeWorkers.Remove(InScene);
	}

	ViewExtensions.RemoveAndCopyValue(InScene, RemovedViewExtension);
}

FComputeGraphTaskWorker* FComputeFrameworkSystem::GetComputeWorker(FSceneInterface const* InScene) const
{
	FScopeLock Lock(&WorkersLock);
	FComputeGraphTaskWorker* const* Found = ComputeWorkers.Find(InScene);
	return Found != nullptr ? *Found : nullptr;
}
