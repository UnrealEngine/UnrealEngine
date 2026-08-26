// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Editor/Transactor.h"
#include "UObject/UObjectArray.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::AIAssistant
{

class FAgentUndoRecordStore;

/**
 * Transaction that tees every object save into a reinstancing-safe record
 * store before delegating to the engine implementation.
 *
 * The engine records this transaction accumulates are used only for
 * bookkeeping (nesting, ContainsObject, GetTransactionObjects); they are never
 * applied, so their binary snapshots are inert. Rollback of the captured
 * changes goes through FAgentUndoRecordStore::RestoreAll, whose tagged records
 * survive Blueprint reinstancing.
 */
class FAgentCaptureTransaction final : public FTransaction
{
public:
	/**
	 * Construct a capture transaction.
	 *
	 * @param InContext Session context passed through to FTransaction.
	 * @param InTitle Display title passed through to FTransaction.
	 * @param bInFlip Whether the base transaction records flip state; passed
	 *        through to FTransaction (the buffer's BeginInternal passes true).
	 */
	explicit FAgentCaptureTransaction(
		const TCHAR* InContext = nullptr,
		const FText& InTitle = FText(),
		bool bInFlip = false)
		: FTransaction(InContext, InTitle, bInFlip)
	{
	}

	/**
	 * Wire the record store that receives safe records for every saved object.
	 *
	 * @param InRecordStore Store to capture into; may be null to disable the
	 *        tee. Not owned; must outlive this transaction.
	 */
	void SetRecordStore(FAgentUndoRecordStore* InRecordStore)
	{
		RecordStore = InRecordStore;
	}

	//~ Begin ITransaction Interface.
	virtual void SaveObject(UObject* Object) override;
	virtual void SaveArray(
		UObject* Object, FScriptArray* Array, int32 Index, int32 Count, int32 Oper,
		int32 ElementSize, uint32 ElementAlignment, STRUCT_DC DefaultConstructor,
		STRUCT_AR Serializer, STRUCT_DTOR Destructor) override;
	virtual void StoreUndo(UObject* Object, TUniquePtr<FChange> UndoChange) override;
	//~ End ITransaction Interface.

private:
	/** Store receiving safe records. Non-owning. */
	FAgentUndoRecordStore* RecordStore = nullptr;
};

/**
 * Tracks transactional objects created while the tracker is alive so a
 * rollback can destroy them (a created object has no pre-state to restore).
 *
 * Registration is scoped to the tracker's lifetime. Loaded objects, transient
 * objects, and objects created off the game thread are ignored - they are not
 * agent world edits. When a Blueprint reinstance replaces instances during the
 * window, HandleObjectsReinstanced keeps tracking consistent: a replacement
 * counts as created only if the instance it replaced was created during the
 * window.
 */
class FAgentCreatedObjectTracker final : public FUObjectArray::FUObjectCreateListener
{
public:
	FAgentCreatedObjectTracker();
	virtual ~FAgentCreatedObjectTracker() override;

	FAgentCreatedObjectTracker(const FAgentCreatedObjectTracker&) = delete;
	FAgentCreatedObjectTracker& operator=(const FAgentCreatedObjectTracker&) = delete;

	//~ Begin FUObjectCreateListener Interface.
	virtual void NotifyUObjectCreated(const UObjectBase* Object, int32 Index) override;
	virtual void OnUObjectArrayShutdown() override;
	//~ End FUObjectCreateListener Interface.

	/**
	 * Reconcile tracking after a Blueprint reinstance. Replacement instances
	 * the reinstancer created are untracked unless the instance they replaced
	 * was itself created during the window, in which case tracking transfers.
	 *
	 * @param OldToNewInstances The reinstancer's old-to-new instance map.
	 */
	void HandleObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstances);

	/**
	 * Mark surviving tracked objects as created in the given store and clear
	 * the tracked set. Objects that died during the window, non-transactional
	 * objects, transient objects, loaded objects, and defaults/archetypes are
	 * skipped.
	 *
	 * @param Store Store that receives the created-object records.
	 */
	void FlushTo(FAgentUndoRecordStore& Store);

private:
	/** Stop listening for object creation. */
	void Unregister();

	/** Objects created while this tracker was registered. */
	TSet<FWeakObjectPtr> CreatedObjects;

	/** Whether the create listener is currently registered. */
	bool bRegistered = false;
};

} // namespace UE::AIAssistant
