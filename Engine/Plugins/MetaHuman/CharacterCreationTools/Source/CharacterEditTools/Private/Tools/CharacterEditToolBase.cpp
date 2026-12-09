// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterEditToolBase.h"

// Core
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Templates/UnrealTemplate.h"

// Engine
#include "Kismet/KismetSystemLibrary.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditToolBase)

#if WITH_EDITOR
bool UCharacterEditToolBase::ModifyToolOnly(bool bAlwaysMarkDirty)
{
	return Super::Modify(bAlwaysMarkDirty);
}

bool UCharacterEditToolBase::Modify(bool bAlwaysMarkDirty)
{
	const bool bSavedToTransactionBuffer = Super::Modify(bAlwaysMarkDirty);

	// Tools notify their host either inside or after their transaction, so a host cannot reliably add the asset to
	// it from the commit handler. Recording it here covers every tool whose own edit was recorded; a tool that isn't
	// transactional, such as the animation preview, edits nothing the asset stores. GIsTransacting excludes undo and
	// redo, which restore the asset from its own record, and bSuppressCommit excludes reconciling, which changes
	// nothing on it.
	if (bSavedToTransactionBuffer && GUndo && !GIsTransacting && !bSuppressCommit)
	{
		if (UObject* Asset = GetEditedAsset())
		{
			Asset->Modify(bAlwaysMarkDirty);
		}
	}

	return bSavedToTransactionBuffer;
}

void UCharacterEditToolBase::PostEditUndo()
{
	Super::PostEditUndo();

	// Reconcile the preview to the restored State under the suppress guard (no nested transaction/persist).
	bSentEmptyChange = false;
	{
		TGuardValue<bool> SuppressCommitGuard(bSuppressCommit, true);
		ReconcileAfterUndo();
	}

	// Undo can restore any part of the state, so listeners get an empty payload and re-read. Reconciles that already
	// sent one (most re-apply through NotifyChanged) would otherwise make every listener refresh twice per undo.
	if (!bSentEmptyChange)
	{
		NotifyChanged();
	}

	// An attached tool's asset was restored by the same transaction, so this re-mirror writes the values it already
	// holds; it keeps hosts in sync that mirror into objects outside the transaction (for example export snapshots).
	BroadcastCommitted(FConstStructView());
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
	if (!GetEditedAsset())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s: tool '%s' is no longer attached to an asset; get the tool again from where it came from."),
			*InOperationName, *ToolName.ToString()));
		return false;
	}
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

void UCharacterEditToolBase::NotifyChanged(FConstStructView Payload)
{
	bSentEmptyChange |= !Payload.IsValid();
	OnChanged.Broadcast(Payload);
}

void UCharacterEditToolBase::NotifyCommitted(FConstStructView Payload)
{
	NotifyChanged(Payload);
	BroadcastCommitted(Payload);
}

void UCharacterEditToolBase::BroadcastCommitted(FConstStructView Payload)
{
	if (!bSuppressCommit)
	{
		OnCommitted.Broadcast(Payload);
	}
}
