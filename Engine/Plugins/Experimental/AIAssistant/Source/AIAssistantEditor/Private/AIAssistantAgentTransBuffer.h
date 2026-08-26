// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/TransBuffer.h"

#include "AIAssistantAgentTransBuffer.generated.h"

namespace UE::AIAssistant
{
	class FAgentUndoRecordStore;
}

/**
 * Transaction buffer for agent tool-call capture windows.
 *
 * Installed as the GEditor->Trans override while an agent tool call runs (see
 * UE::AIAssistant::FTransactionBufferManager), so internal FScopedTransaction /
 * BeginTransaction calls made by tools route here instead of the editor's undo
 * queue. Every transaction it begins is a FAgentCaptureTransaction wired to the
 * record store, so Modify() snapshots tee into reinstancing-safe records.
 *
 * Undo and Redo are refused: applying the captured engine records would
 * flip-deserialize snapshots that go stale under Blueprint reinstancing - the
 * crash path this buffer exists to avoid. Rollback of agent work goes through
 * the record store instead.
 */
UCLASS(transient)
class UAIAssistantAgentTransBuffer : public UTransBuffer
{
	GENERATED_BODY()

public:
	/**
	 * Wire the record store that transactions begun by this buffer capture into.
	 *
	 * @param InRecordStore Store receiving safe records; may be null to disable
	 *        capture. Not owned; must outlive any active transaction.
	 */
	void SetRecordStore(UE::AIAssistant::FAgentUndoRecordStore* InRecordStore);

	//~ Begin UTransactor Interface.
	virtual int32 Begin(const TCHAR* SessionContext, const FText& Description) override;
	virtual bool Undo(bool bCanRedo = true) override;
	virtual bool Redo() override;
	//~ End UTransactor Interface.

private:
	/** Store wired into transactions this buffer begins. Non-owning. */
	UE::AIAssistant::FAgentUndoRecordStore* RecordStore = nullptr;
};
