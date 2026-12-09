// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

// CoreUObject
#include "StructUtils/StructView.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"

#include "CharacterEditToolBase.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class FCharacterEditAssetLock;
class FCharacterEditOperation;

/**
 * Change event of a tool. The payload is a tool-defined struct that says what changed, so a listener can skip what
 * it does not follow; it borrows the sender's memory, so a listener that keeps it copies it (e.g. to FInstancedStruct).
 * An empty payload means "anything may have changed, re-read".
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnCharacterEditToolChange, FConstStructView /*Payload*/);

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
	/**
	 * Fired after any working-state change (live or committed), including undo and redo; always precedes OnCommitted.
	 * Host re-seeds of the state fire only this, so listeners that follow the state bind here.
	 */
	FOnCharacterEditToolChange OnChanged;

	/**
	 * Fired when a committed edit should be persisted (not during live edits), with the payload of the OnChanged
	 * before it. Suppressed on reconcile paths.
	 */
	FOnCharacterEditToolChange OnCommitted;

	/** Host-assigned tool identifier; the key used to register and persist this tool. */
	UPROPERTY(VisibleAnywhere, Category = "State", Transient, NonTransactional)
	FName ToolName;

#if WITH_EDITOR
	//~Begin UObject interface
	/**
	 * Also records the edited asset in any transaction the tool records itself in, so undo restores the asset together
	 * with the tool. The asset, not the tool, is the source of truth; the tool's own record only keeps its working state
	 * in step.
	 */
	UE_API virtual bool Modify(bool bAlwaysMarkDirty = true) override;

	/**
	 * Reconciles the preview to the undo-restored State, then fires OnChanged and OnCommitted with an empty payload so
	 * listeners re-read and the host can refresh what depends on it. OnChanged is not repeated when the reconcile
	 * already fired it with an empty payload. The asset needs no mirroring: it is in the same undo step and has been
	 * restored already.
	 */
	UE_API virtual void PostEditUndo() override;
	//~End UObject interface
#endif

	/**
	 * Detaches the tool from its session (release non-transacted host resources). The host MUST call this on
	 * teardown: an undo transaction can outlive the session and drive reconcile into freed resources otherwise.
	 */
	UE_API virtual void Shutdown();

	/** Attaches the tool to the lock of the asset it edits. The tool's host calls this; null detaches it. */
	UE_API void SetAssetLock(TSharedPtr<FCharacterEditAssetLock> InLock);

	/** The asset this tool edits, or null when the tool is detached or the asset has gone. */
	UE_API UObject* GetEditedAsset() const;

protected:
#if WITH_EDITOR
	/**
	 * Records only the tool, not its edited asset, for edits to settings the asset does not store, such as viewport
	 * debug settings. Such an edit would otherwise dirty the asset and copy all of it into the undo buffer.
	 */
	UE_API bool ModifyToolOnly(bool bAlwaysMarkDirty = true);
#endif

	/**
	 * Starts a script-facing operation on the edited asset. Raises a script error and returns an unacquired
	 * operation when the tool is detached, its asset has gone, or another operation on the asset is in flight.
	 */
	UE_API FCharacterEditOperation BeginScriptOperation(const FString& InOperationName) const;

	/** For script-facing queries: raises a script error and returns false when the tool is detached or its asset has gone. */
	UE_API bool CheckScriptAttached(const FString& InOperationName) const;

	/** Broadcasts OnChanged only (live edit, no persist). An empty payload means "anything may have changed". */
	UE_API void NotifyChanged(FConstStructView Payload = {});

	/** Broadcasts OnChanged, then OnCommitted unless bSuppressCommit is set, both with Payload. */
	UE_API void NotifyCommitted(FConstStructView Payload = {});

	/** Re-applies the undo-restored State to the preview. Runs under the suppress guard: no transaction/commit. */
	virtual void ReconcileAfterUndo() PURE_VIRTUAL(UCharacterEditToolBase::ReconcileAfterUndo, );

	/** When true, NotifyCommitted suppresses OnCommitted and setters open no transaction (reconcile paths). */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "State")
	bool bSuppressCommit = false;

	/** Optional undo-transaction label for committing setters; empty falls back to a default. */
	UPROPERTY(VisibleAnywhere, Transient, NonTransactional, Category = "State")
	FText TransactionSessionName;

private:
	/** Broadcasts OnCommitted unless bSuppressCommit is set. */
	void BroadcastCommitted(FConstStructView Payload);

	TWeakPtr<FCharacterEditAssetLock> AssetLock;

	/** Set by every OnChanged with an empty payload, so PostEditUndo does not repeat one its reconcile already sent. */
	bool bSentEmptyChange = false;
};

#undef UE_API