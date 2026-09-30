// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry/TransactionBufferOverride.h"

#include "AIAssistantAgentUndoRecords.h"

class UAIAssistantAgentTransBuffer;
enum class EPackageReloadPhase : uint8;
class FPackageReloadedEvent;

namespace UE::AIAssistant
{

class FAgentCreatedObjectTracker;

/**
 * Per-conversation undo for agent tool calls.
 *
 * Owns the capture side (an agent transaction buffer temporarily overriding
 * GEditor->Trans plus a created-object tracker, together a "capture window")
 * and the undo side (per-conversation queues of committed windows built on
 * reinstancing-safe records). Agent edits never enter the editor's own undo
 * queue, and rollback never goes through UEditorEngine::UndoTransaction - no
 * engine transaction record is ever applied, and no global undo broadcast
 * reaches open asset editors. Blueprint reinstancing remaps every live record
 * store the same way the engine fixes up its own transaction buffer.
 *
 * Editor lifecycle events that reset the editor undo queue (PIE, map change,
 * package reload) drop the agent queues too; record validation at restore
 * time is the backstop for anything the triggers miss. Every method runs on
 * the game thread, construction and destruction included.
 */
class FAgentUndoManager final
{
public:
	FAgentUndoManager();
	~FAgentUndoManager();

	FAgentUndoManager(const FAgentUndoManager&) = delete;
	FAgentUndoManager& operator=(const FAgentUndoManager&) = delete;

	/**
	 * Open a capture window for one tool call. Flushes pending Blueprint
	 * compilation so compile-on-load reinstances land outside the window,
	 * then overrides the global transaction buffer with the isolated agent
	 * buffer and starts capturing.
	 *
	 * @param ConversationId Conversation the window's entry belongs to.
	 * @param ToolCallName Tool name, for entry metadata and logging.
	 * @return Success, or an error describing why capture cannot start (a
	 *         window is already open, a user transaction is active, ...).
	 */
	TValueOrError<void, FString> OpenCaptureWindow(
		const FString& ConversationId, const FString& ToolCallName);

	/**
	 * Commit the open window: flush created-object tracking, restore the
	 * global buffer, and queue the window as an undo entry for its
	 * conversation (windows that captured nothing queue nothing). No-op if no
	 * window is open.
	 */
	void CommitCaptureWindow();

	/**
	 * Abort the open window: restore the global buffer, then roll back every
	 * change captured in the window through the record store's validated
	 * restore. Nothing is queued. No-op if no window is open.
	 *
	 * @return One report per record, in restore order.
	 */
	TArray<FAgentRecordRestoreReport> AbortCaptureWindow();

	/**
	 * Close and discard the open window without restoring anything and without
	 * queueing an entry (a tool-call scope destroyed without Complete or
	 * Abort). The window's changes stay applied, so queued entries are blocked
	 * from restoring over them first. No-op if no window is open.
	 */
	void DiscardCaptureWindow();

	/** @return true while a capture window is open. */
	bool IsCaptureWindowOpen() const;

	/**
	 * Undo the newest committed entry for a conversation. A record that
	 * restores goes back the way the agent found it whatever has happened to it
	 * since; records that cannot be applied safely - excluded classes, classes
	 * with a newer version, unresolvable objects - are skipped, as are those a
	 * later capture still holds, so read the reports rather than assuming a
	 * full rollback.
	 *
	 * @param ConversationId Conversation whose newest entry is undone.
	 * @return Restore reports, or unset if the conversation has no entries.
	 */
	TOptional<TArray<FAgentRecordRestoreReport>> UndoLastEntry(const FString& ConversationId);

	/**
	 * Undo every committed entry for a conversation, newest first (a rejected
	 * pending-file decision). A record that restores goes back the way the agent
	 * found it whatever has happened to it since; records that cannot be applied
	 * safely, and those a later capture still holds, are skipped, so read the
	 * reports.
	 *
	 * @param ConversationId Conversation whose entries are undone.
	 * @return Restore reports across all undone entries, in restore order.
	 */
	TArray<FAgentRecordRestoreReport> UndoAllEntries(const FString& ConversationId);

	/**
	 * Long package names touched by a conversation's committed entries, for
	 * pending-file reporting.
	 *
	 * @param ConversationId Conversation to report packages for.
	 * @return Unique long package names.
	 */
	TSet<FString> GetTouchedPackageNames(const FString& ConversationId) const;

	/**
	 * Set a callback invoked whenever conversations' committed entries change
	 * (commit, undo, drop, budget eviction), with the affected conversation
	 * IDs. Owners use it to refresh user-facing views of the queue.
	 *
	 * @param InOnEntriesChanged Change callback; may be null to disconnect.
	 */
	void SetOnEntriesChanged(TFunction<void(const TArray<FString>&)> InOnEntriesChanged);

	/**
	 * Number of committed undo entries for a conversation.
	 *
	 * @param ConversationId Conversation to count entries for.
	 * @return Entry count.
	 */
	int32 GetEntryCount(const FString& ConversationId) const;

	/**
	 * Drop all committed entries for one conversation without restoring, keeping
	 * their changes for good. Entries queued earlier are blocked from restoring
	 * over those changes, since after this nothing records that the dropped
	 * entries held those objects.
	 *
	 * @param ConversationId Conversation whose entries are dropped.
	 */
	void DropConversation(const FString& ConversationId);

	/**
	 * Drop every queue and discard any open window without restoring.
	 *
	 * @param Reason Human-readable reason, logged for diagnosis.
	 */
	void DropAll(const FString& Reason);

private:
	// Lets specs drive the private lifecycle handlers without broadcasting
	// engine-global delegates (whose other listeners misbehave headless).
	friend class FAgentUndoManagerTestAccessor;

	/** One committed capture window. */
	struct FAgentUndoEntry
	{
		FString ConversationId;
		FString ToolCallName;
		TSharedPtr<FAgentUndoRecordStore> Records;
	};

	/** State that only exists while a capture window is open. */
	struct FOpenWindow
	{
		FString ConversationId;
		FString ToolCallName;
		TSharedPtr<FAgentUndoRecordStore> Store;
		TUniquePtr<FAgentCreatedObjectTracker> Tracker;
		TOptional<UE::ToolsetRegistry::FTransactionBufferOverride> CaptureOverride;
	};

	/**
	 * Close the open window's capture machinery (tracker flush, transaction
	 * end, global-buffer restore) and hand back its record store.
	 */
	TSharedPtr<FAgentUndoRecordStore> CloseCaptureWindow();

	/**
	 * Objects held after this entry: the entries still queued past it, which
	 * being oldest-first were committed later, plus the open window if there is
	 * one. Each holds the state a restore of this entry would overwrite.
	 *
	 * Flushes the open window's created-object tracker into its store, so that
	 * what the window has built so far counts as held rather than waiting for
	 * the window to close.
	 *
	 * @param EntryIndex Index of the entry about to be restored.
	 * @return Objects held later; empty when nothing outranks this entry.
	 */
	TSet<const UObject*> CollectObjectsHeldAfter(int32 EntryIndex);

	/** Drop the oldest entries until the queue fits the byte budget. */
	void EnforceQueueBudget();

	/** Invoke the entries-changed callback for the given conversations. */
	void NotifyEntriesChanged(const TArray<FString>& ConversationIds);

	void HandleObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstances);
	void HandlePreBeginPIE(const bool bIsSimulating);
	void HandleMapChange(uint32 MapChangeFlags);
	void HandleMapOpened(const FString& Filename, bool bAsTemplate);
	void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);

	/**
	 * Registered name of the capture buffer; the FName number part carries a
	 * per-instance serial so the string part is hashed once and every
	 * instance's name is unique.
	 */
	FName BufferName;

	/**
	 * Capture buffer; its FTransactionBufferManager registration under
	 * BufferName is its only GC root, so it is used only while registered.
	 */
	TObjectPtr<UAIAssistantAgentTransBuffer> Buffer;

	/** Open capture window, if any. */
	TUniquePtr<FOpenWindow> OpenWindow;

	/** Committed entries, oldest first, across all conversations. */
	TArray<TUniquePtr<FAgentUndoEntry>> Entries;

	/** Byte budget for all queued entries; oldest entries drop first. */
	SIZE_T MaxQueuedBytes = 0;

	/** Called with affected conversation IDs when committed entries change. */
	TFunction<void(const TArray<FString>&)> OnEntriesChanged;

	FDelegateHandle ObjectsReinstancedHandle;
	FDelegateHandle PreBeginPIEHandle;
	FDelegateHandle MapChangeHandle;
	FDelegateHandle MapOpenedHandle;
	FDelegateHandle PackageReloadedHandle;
};

} // namespace UE::AIAssistant
