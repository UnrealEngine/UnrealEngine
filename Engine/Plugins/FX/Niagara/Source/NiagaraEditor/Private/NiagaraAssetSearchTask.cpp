// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraAssetSearchTask.h"

#include "Engine/AssetManager.h"

void FNiagaraAssetSearchTask::Start(const TArray<FSoftObjectPath>& InPaths)
{
	Cancel();
	if (InPaths.IsEmpty())
	{
		return;
	}
	UnprocessedPaths = InPaths;
	TotalCount = InPaths.Num();
	ProcessedCount = 0;
	bActive = true;
	++InvocationGeneration;
	Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(InPaths, FStreamableDelegate());
}

void FNiagaraAssetSearchTask::Cancel()
{
	bActive = false;
	++InvocationGeneration;
	UnprocessedPaths.Empty();
	Handle.Reset();
	// TotalCount and ProcessedCount left intact so the UI can report progress at cancel.
}

bool FNiagaraAssetSearchTask::Tick(int32 MaxAssetsThisTick)
{
	if (!bActive)
	{
		return false;
	}

	TArray<TObjectPtr<UObject>> ReadyAssets;
	ReadyAssets.Reserve(MaxAssetsThisTick);
	for (int32 i = UnprocessedPaths.Num() - 1; i >= 0 && ReadyAssets.Num() < MaxAssetsThisTick; --i)
	{
		UObject* Asset = UnprocessedPaths[i].ResolveObject();
		if (Asset == nullptr)
		{
			continue;
		}
		UnprocessedPaths.RemoveAt(i, EAllowShrinking::No);
		++ProcessedCount;
		ReadyAssets.Add(Asset);
	}

	// Streamable load finished but a path still doesn't resolve — broken redirector or deleted asset.
	// A null handle means nothing needed streaming (all already in memory), so treat it as completed —
	// otherwise an unresolvable path would never drain and the task would tick forever.
	const bool bLoadCompleted = !Handle.IsValid() || Handle->HasLoadCompleted();
	if (bLoadCompleted)
	{
		for (int32 i = UnprocessedPaths.Num() - 1; i >= 0; --i)
		{
			if (UnprocessedPaths[i].ResolveObject() == nullptr)
			{
				UnprocessedPaths.RemoveAt(i, EAllowShrinking::No);
				++ProcessedCount;
			}
		}
	}

	const int32 LoopGeneration = InvocationGeneration;
	for (UObject* Asset : ReadyAssets)
	{
		OnAssetReady.ExecuteIfBound(Asset);
		if (InvocationGeneration != LoopGeneration)
		{
			return bActive;
		}
	}

	if (UnprocessedPaths.IsEmpty())
	{
		bActive = false;
		Handle.Reset();
		OnComplete.ExecuteIfBound(ProcessedCount);
		return false;
	}
	return true;
}
