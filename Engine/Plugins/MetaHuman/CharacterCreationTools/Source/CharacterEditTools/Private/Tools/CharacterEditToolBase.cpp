// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterEditToolBase.h"

// Core
#include "Containers/UnrealString.h"
#include "Templates/UnrealTemplate.h"

// Engine
#include "Kismet/KismetSystemLibrary.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditToolBase)

#if WITH_EDITOR
void UCharacterEditToolBase::PostEditUndo()
{
	Super::PostEditUndo();

	// Reconcile the preview to the restored State under the suppress guard (no nested transaction/persist).
	{
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		ReconcileAfterUndo();
	}

	// The asset isn't part of this tool-only transaction, so its mirror is stale; have the host re-mirror it.
	OnCommitted.Broadcast();
}
#endif

void UCharacterEditToolBase::Shutdown()
{
}

void UCharacterEditToolBase::SetAssetLock(TSharedPtr<FCharacterEditAssetLock> InLock)
{
	AssetLock = InLock;
}

UObject* UCharacterEditToolBase::GetEditedAsset() const
{
	const TSharedPtr<FCharacterEditAssetLock> Lock = AssetLock.Pin();
	return Lock.IsValid() ? Lock->GetAsset() : nullptr;
}

bool UCharacterEditToolBase::CheckScriptAttached(const FString& InOperationName) const
{
	const TSharedPtr<FCharacterEditAssetLock> Lock = AssetLock.Pin();
	if (!Lock.IsValid() || !Lock->GetAsset())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: tool '%s' is no longer attached to an asset; get the tool again from the character editing subsystem."),
			*InOperationName, *ToolName.ToString()));
		return false;
	}

	Lock->MarkUsed();
	return true;
}

FCharacterEditOperation UCharacterEditToolBase::BeginScriptOperation(const FString& InOperationName) const
{
	if (!CheckScriptAttached(InOperationName))
	{
		return FCharacterEditOperation();
	}

	const TSharedPtr<FCharacterEditAssetLock> Lock = AssetLock.Pin();
	FCharacterEditOperation Operation = FCharacterEditOperation::TryBegin(Lock.ToSharedRef(), InOperationName);
	if (!Operation.IsAcquired())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: '%s' is busy with '%s'; await it before starting another operation."),
			*InOperationName, *GetNameSafe(Lock->GetAsset()), *Lock->GetHolderName()));
	}
	return Operation;
}

void UCharacterEditToolBase::NotifyChanged()
{
	OnChanged.Broadcast();
}

void UCharacterEditToolBase::NotifyCommitted()
{
	OnChanged.Broadcast();

	if (!bSuppressCommit)
	{
		OnCommitted.Broadcast();
	}
}
