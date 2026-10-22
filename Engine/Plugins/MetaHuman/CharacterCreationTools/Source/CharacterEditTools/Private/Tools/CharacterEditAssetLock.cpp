// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterEditAssetLock.h"

// Core
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

// CoreUObject
#include "UObject/Object.h"

FCharacterEditAssetLock::FCharacterEditAssetLock(UObject* InAsset)
	: Asset(InAsset)
{
}

UObject* FCharacterEditAssetLock::GetAsset() const
{
	return Asset.Get();
}

bool FCharacterEditAssetLock::IsHeld() const
{
	return bIsHeld;
}

const FString& FCharacterEditAssetLock::GetHolderName() const
{
	return HolderName;
}

void FCharacterEditAssetLock::MarkUsed()
{
	LastUseTime = FPlatformTime::Seconds();
}

double FCharacterEditAssetLock::GetLastUseTime() const
{
	return LastUseTime;
}

FCharacterEditOperation::~FCharacterEditOperation()
{
	Release();
}

FCharacterEditOperation::FCharacterEditOperation(FCharacterEditOperation&& Other)
	: Lock(MoveTemp(Other.Lock))
{
	Other.Lock.Reset();
}

FCharacterEditOperation& FCharacterEditOperation::operator=(FCharacterEditOperation&& Other)
{
	if (this != &Other)
	{
		Release();
		Lock = MoveTemp(Other.Lock);
		Other.Lock.Reset();
	}
	return *this;
}

FCharacterEditOperation FCharacterEditOperation::TryBegin(const TSharedRef<FCharacterEditAssetLock>& InLock, const FString& InOperationName)
{
	FCharacterEditOperation Operation;
	if (!InLock->bIsHeld)
	{
		InLock->bIsHeld = true;
		InLock->HolderName = InOperationName;
		Operation.Lock = InLock;
	}
	return Operation;
}

bool FCharacterEditOperation::IsAcquired() const
{
	return Lock.IsValid();
}

void FCharacterEditOperation::Release()
{
	if (Lock.IsValid())
	{
		check(Lock->bIsHeld);
		// Finishing counts as use, so an operation longer than an idle timeout doesn't leave the asset looking idle.
		Lock->MarkUsed();
		Lock->bIsHeld = false;
		Lock->HolderName.Reset();
		Lock.Reset();
	}
}
