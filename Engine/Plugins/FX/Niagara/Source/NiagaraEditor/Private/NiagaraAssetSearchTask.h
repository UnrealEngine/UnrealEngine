// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Engine/StreamableManager.h"
#include "UObject/SoftObjectPath.h"

/**
 * Drives an async-load + per-asset-callback flow used by the in-editor Niagara search tools.
 */
class FNiagaraAssetSearchTask
{
public:
	DECLARE_DELEGATE_OneParam(FOnAssetReady, UObject* /*Asset*/);
	DECLARE_DELEGATE_OneParam(FOnSearchComplete, int32 /*NumProcessed*/);

	void Start(const TArray<FSoftObjectPath>& InPaths);
	void Cancel();
	bool Tick(int32 MaxAssetsThisTick = 5);

	bool IsActive() const { return bActive; }
	int32 GetTotal() const { return TotalCount; }
	int32 GetProcessed() const { return ProcessedCount; }
	int32 GetRemaining() const { return UnprocessedPaths.Num(); }

	FOnAssetReady OnAssetReady;
	FOnSearchComplete OnComplete;

private:
	bool bActive = false;
	int32 TotalCount = 0;
	int32 ProcessedCount = 0;
	int32 InvocationGeneration = 0;
	TArray<FSoftObjectPath> UnprocessedPaths;
	TSharedPtr<FStreamableHandle> Handle;
};
