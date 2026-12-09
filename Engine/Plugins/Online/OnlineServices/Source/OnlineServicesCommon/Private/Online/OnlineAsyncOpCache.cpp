// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineAsyncOpCache.h"
#include "Online/OnlineExecHandler.h"
#include "Online/OnlineServicesCommon.h"

#include "HAL/IConsoleManager.h"

namespace UE::Online {

static TAutoConsoleVariable<int32> CVarCacheOperationConfig(
	TEXT("OnlineServices.CacheOperationConfig"),
	1,
	TEXT("If true, cache the per-operation config loaded when creating joinable/mergeable ops, avoiding a GConfig read per operation. Only active for services that reload config on hotfix, and invalidated when their config sections change."),
	ECVF_Default);

TSharedRef<FOnlineAsyncOpCache> FOnlineAsyncOpCache::GetSharedThis()
{
	return TSharedRef<FOnlineAsyncOpCache>(Services.AsShared(), this);
}

void FOnlineAsyncOpCache::SetAllowOperationConfigCache(bool bInAllow)
{
	bAllowOperationConfigCache = bInAllow;
	if (!bInAllow)
	{
		CachedOperationConfigs.Reset();
	}
}

void FOnlineAsyncOpCache::InvalidateOperationConfigCache()
{
	CachedOperationConfigs.Reset();
}

void FOnlineAsyncOpCache::LoadOperationConfig(FOperationConfig& OutConfig, const TArray<FString>& ConfigSectionHierarchy)
{
	check(LoadConfigFn);

	if (bAllowOperationConfigCache && CVarCacheOperationConfig.GetValueOnAnyThread() != 0)
	{
		// Cache the config loaded from the full section hierarchy, same as the uncached path.
		// InvalidateOperationConfigCache clears this when this service's config sections change, matching how LoadCommonConfig reloads its config.
		const FString CacheKey = FString::Join(ConfigSectionHierarchy, TEXT("|"));
		if (const FOperationConfig* CachedConfig = CachedOperationConfigs.Find(CacheKey))
		{
			OutConfig = *CachedConfig;
			return;
		}

		LoadConfigFn(OutConfig, ConfigSectionHierarchy);
		CachedOperationConfigs.Add(CacheKey, OutConfig);
		return;
	}

	LoadConfigFn(OutConfig, ConfigSectionHierarchy);
}

void FOnlineAsyncOpCache::ClearAllCallbacks()
{
	for (const TUniquePtr<IWrappedOperation>& WrappedOp : IndependentOperations)
	{
		WrappedOp->ClearCallback();
	}

	for (const TPair<FAccountId, TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>>& UserOperationPair : UserOperations)
	{
		ClearCallbacks(UserOperationPair.Value);
	}

	ClearCallbacks(Operations);
}

void FOnlineAsyncOpCache::CancelAll()
{
	// Move to temp array instead of using IndependentOperations directly because Cancel will remove from that array during for loop
	TArray<TUniquePtr<IWrappedOperation>> TempIndependentOperations = MoveTemp(IndependentOperations);
	for (const TUniquePtr<IWrappedOperation>& WrappedOp : TempIndependentOperations)
	{
		WrappedOp->Cancel();
	}

	for (const TPair<FAccountId, TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>>& UserOperationPair : UserOperations)
	{
		CancelOperations(UserOperationPair.Value);
	}

	CancelOperations(Operations);
}

bool FOnlineAsyncOpCache::HasAnyRunningOperation() const
{
	for (const TUniquePtr<IWrappedOperation>& WrappedOp : IndependentOperations)
	{
		if (WrappedOp->GetAsyncOpState() < EAsyncOpState::Complete)
		{
			return true;
		}
	}

	for (const TPair<FAccountId, TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>>& UserOperationPair : UserOperations)
	{
		if (HasAnyRunningOperationIn(UserOperationPair.Value))
		{
			return true;
		}
	}

	return HasAnyRunningOperationIn(Operations);
}

bool FOnlineAsyncOpCache::HasAnyRunningOperationIn(const TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& InOperations) const
{
	for (const TPair<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& OperationPair : InOperations)
	{
		const TUniquePtr<IWrappedOperation>& WrappedOp = OperationPair.Value;
		if (WrappedOp->GetAsyncOpState() < EAsyncOpState::Complete)
		{
			return true;
		}
	}

	return false;
}

void FOnlineAsyncOpCache::ClearCallbacks(const TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& InOperations)
{
	for (const TPair<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& OperationPair : InOperations)
	{
		const TUniquePtr<IWrappedOperation>& WrappedOp = OperationPair.Value;
		WrappedOp->ClearCallback();
	}
}

void FOnlineAsyncOpCache::CancelOperations(const TMap<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& InOperations)
{
	bool bAllCanceled = false;
	while (!bAllCanceled)
	{
		bAllCanceled = true;

		for (const TPair<FWrappedOperationKey, TUniquePtr<IWrappedOperation>>& OperationPair : InOperations)
		{
			const TUniquePtr<IWrappedOperation>& WrappedOp = OperationPair.Value;
			if (WrappedOp->GetAsyncOpState() < EAsyncOpState::Complete)
			{
				WrappedOp->Cancel();
				bAllCanceled = false;
				// InOperations changed during Cancel(), can't continue here in the for loop.
				break;
			}
		}
	}
}

/* UE::Online*/ }
