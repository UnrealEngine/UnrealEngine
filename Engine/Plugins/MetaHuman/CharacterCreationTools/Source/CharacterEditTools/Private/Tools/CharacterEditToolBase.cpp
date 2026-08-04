// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterEditToolBase.h"

// Core
#include "Templates/UnrealTemplate.h"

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
