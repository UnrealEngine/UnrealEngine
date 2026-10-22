// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

#include "CharacterEditToolBase.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class FCharacterEditAssetLock;
class FCharacterEditOperation;

/**
 * Abstract base for the editor "state tools": owns a working edit-state, applies it to a host preview, and
 * notifies the host to persist on change. Derived tools own their own typed State + GetState()/SetState();
 * the base centralises the change/commit delegates and the undo contract.
 */
UCLASS(MinimalAPI, Abstract, Transient)
class UCharacterEditToolBase : public UObject
{
	GENERATED_BODY()

public:
	/** Fired after any working-state change (live or committed); always precedes OnCommitted. */
	FSimpleMulticastDelegate OnChanged;

	/** Fired when a committed edit should be persisted (not during live edits). Suppressed on reconcile paths. */
	FSimpleMulticastDelegate OnCommitted;

	/** Host-assigned tool identifier; the key used to register and persist this tool. */
	UPROPERTY(VisibleAnywhere, Category = "State", Transient, NonTransactional)
	FName ToolName;

#if WITH_EDITOR
	//~Begin UObject interface
	/** Reconciles the preview to the undo-restored State, then fires OnCommitted to re-mirror onto the asset. */
	UE_API virtual void PostEditUndo() override;
	//~End UObject interface
#endif

	/**
	 * Detaches the tool from its session (release non-transacted host resources). The host MUST call this on
	 * teardown: an undo transaction can outlive the session and drive reconcile into freed resources otherwise.
	 */
	UE_API virtual void Shutdown();

	/** Attaches the tool to the lock of the asset it edits. The tool's session owner calls this; null detaches it. */
	UE_API void SetAssetLock(TSharedPtr<FCharacterEditAssetLock> InLock);

	/** The asset this tool edits, or null when the tool is detached or the asset has gone. */
	UE_API UObject* GetEditedAsset() const;

protected:
	/**
	 * Starts a script-facing operation on the edited asset. Raises a script error and returns an unacquired
	 * operation when the tool is detached, its asset has gone, or another operation on the asset is in flight.
	 */
	UE_API FCharacterEditOperation BeginScriptOperation(const FString& InOperationName) const;

	/**
	 * For script-facing queries: raises a script error and returns false when the tool is detached or its asset has gone.
	 * Every script entry point must call this or BeginScriptOperation, which also records the use so the asset's session
	 * doesn't time out while a script holds the tool.
	 */
	UE_API bool CheckScriptAttached(const FString& InOperationName) const;

	/** Broadcasts OnChanged only (live edit, no persist). */
	UE_API void NotifyChanged();

	/** Broadcasts OnChanged, then OnCommitted unless bSuppressCommit is set. */
	UE_API void NotifyCommitted();

	/** Re-applies the undo-restored State to the preview. Runs under the suppress guard: no transaction/commit. */
	virtual void ReconcileAfterUndo() PURE_VIRTUAL(UCharacterEditToolBase::ReconcileAfterUndo, );

	/** When true, NotifyCommitted suppresses OnCommitted and setters open no transaction (reconcile paths). */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "State")
	bool bSuppressCommit = false;

	/** Optional undo-transaction label for committing setters; empty falls back to a default. */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "State")
	FText TransactionSessionName;

private:
	TWeakPtr<FCharacterEditAssetLock> AssetLock;
};

#undef UE_API