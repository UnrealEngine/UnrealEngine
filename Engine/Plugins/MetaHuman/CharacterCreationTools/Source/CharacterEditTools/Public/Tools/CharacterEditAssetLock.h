// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/WeakObjectPtr.h"

#define UE_API CHARACTEREDITTOOLS_API

class UObject;

/**
 * Serializes tool operations on one edited asset. An operation holds the lock from the call until its work,
 * including any work still in flight after the call returns, has landed or failed. Direct property edits on the
 * asset are deliberately not blocked; they only invalidate tool caches.
 */
class FCharacterEditAssetLock : public TSharedFromThis<FCharacterEditAssetLock>
{
public:
	UE_API explicit FCharacterEditAssetLock(UObject* InAsset);

	/** The locked asset, or null once it has been deleted, unloaded or replaced by a reload. */
	UE_API UObject* GetAsset() const;

	UE_API bool IsHeld() const;

	/** The name of the operation holding the lock; empty when the lock is free. */
	UE_API const FString& GetHolderName() const;

	/** Records that a script used one of the asset's tools, so whoever owns the lock can tell an idle asset from a busy one. */
	UE_API void MarkUsed();

	/** When a script last used one of the asset's tools, in FPlatformTime::Seconds; 0 if never. */
	UE_API double GetLastUseTime() const;

private:
	friend class FCharacterEditOperation;

	TWeakObjectPtr<UObject> Asset;
	FString HolderName;
	bool bIsHeld = false;
	double LastUseTime = 0.0;
};

/**
 * Move-only ownership of an asset lock for one operation. Releases the lock when destroyed, so an async operation
 * keeps the lock by keeping this alive until its work completes.
 */
class FCharacterEditOperation
{
public:
	FCharacterEditOperation() = default;
	UE_API ~FCharacterEditOperation();

	UE_API FCharacterEditOperation(FCharacterEditOperation&& Other);
	UE_API FCharacterEditOperation& operator=(FCharacterEditOperation&& Other);

	FCharacterEditOperation(const FCharacterEditOperation&) = delete;
	FCharacterEditOperation& operator=(const FCharacterEditOperation&) = delete;

	/** Takes the lock for InOperationName. Returns an unacquired operation when another operation holds it. */
	UE_API static FCharacterEditOperation TryBegin(const TSharedRef<FCharacterEditAssetLock>& InLock, const FString& InOperationName);

	UE_API bool IsAcquired() const;

	/** Releases the lock early. Safe to call more than once. */
	UE_API void Release();

private:
	TSharedPtr<FCharacterEditAssetLock> Lock;
};

#undef UE_API
