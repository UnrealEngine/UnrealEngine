// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "AIAssistantAgentUndoRecords.h"

class UAIAssistantAgentTransBuffer;
enum class EPackageReloadPhase : uint8;
class FPackageReloadedEvent;

namespace UE::AIAssistant
{

class FAgentCreatedObjectTracker;

/**
 * Selects how agent tool-call edits are captured and reverted.
 *
 * The mode is fixed at construction. Production selects it from the
 * ai.assistant.agent_undo.per_agent_undo_stack CVar; tests inject it directly.
 */
enum class EAgentUndoMode : uint8
{
	/**
	 * Edits are captured in an isolated per-agent transaction buffer and rolled
	 * back through reinstancing-safe records. Agent edits never enter the
	 * editor's own undo queue; reject is always safe. This is the safe path and
	 * the constructor default, so bare construction and existing tests stay safe.
	 */
	PerAgentStack,

	/**
	 * Edits are ordinary transactions on the editor's global undo buffer, so the
	 * user can Ctrl+Z them (interleaved with their own edits). This is the
	 * crash-exposed path: a user undo across a step a Blueprint reinstance
	 * poisoned can crash, the same ambient risk as manual editing. The
	 * programmatic reject is guarded (flush at first activity, detect a
	 * reinstance, and refuse the undo-to-anchor rather than flip a poisoned
	 * record); the user's own Ctrl+Z is engine-native and unguardable.
	 */
	GlobalStack,
};

/**
 * Per-conversation undo for agent tool calls.
 *
 * In the default per-agent mode, owns the capture side (an agent transaction
 * buffer temporarily overriding GEditor->Trans plus a created-object tracker,
 * together a "capture window") and the undo side (per-conversation queues of
 * committed windows built on reinstancing-safe records). Agent edits never
 * enter the editor's own undo queue, and rollback never goes through
 * UEditorEngine::UndoTransaction - no engine transaction record is ever
 * applied, and no global undo broadcast reaches open asset editors. Blueprint
 * reinstancing remaps every live record store the same way the engine fixes
 * up its own transaction buffer.
 *
 * In global-stack mode, tool edits are instead ordinary transactions on the
 * editor's own undo buffer: nothing is queued here, rollback IS
 * UEditorEngine::UndoTransaction back to a per-conversation anchor, and
 * interleaved user edits are undone along with the agent's (see
 * EAgentUndoMode::GlobalStack for the risk trade-off).
 *
 * Editor lifecycle events that reset the editor undo queue (PIE, map change,
 * package reload) drop the agent queues too; record validation at restore
 * time is the backstop for anything the triggers miss. All methods run on
 * the game thread.
 */
class FAgentUndoManager final
{
public:
	/**
	 * @param InMode Capture/revert strategy. Defaults to the safe per-agent stack
	 *        so bare construction and existing specs keep today's behavior;
	 *        production passes the CVar-derived mode explicitly.
	 */
	explicit FAgentUndoManager(EAgentUndoMode InMode = EAgentUndoMode::PerAgentStack);
	~FAgentUndoManager();

	FAgentUndoManager(const FAgentUndoManager&) = delete;
	FAgentUndoManager& operator=(const FAgentUndoManager&) = delete;

	/**
	 * Open a capture window for one tool call. Flushes pending Blueprint
	 * compilation so compile-on-load reinstances land outside the window,
	 * then starts capturing: per-agent mode overrides the global transaction
	 * buffer with the isolated agent buffer; global-stack mode begins a
	 * native transaction on the editor's own buffer and establishes the
	 * conversation's anchor on first use.
	 *
	 * @param ConversationId Conversation the window's entry belongs to.
	 * @param ToolCallName Tool name, for entry metadata and logging.
	 * @return Success, or an error describing why capture cannot start (a
	 *         window is already open, a user transaction is active, ...).
	 */
	TValueOrError<void, FString> OpenCaptureWindow(
		const FString& ConversationId, const FString& ToolCallName);

	/**
	 * Commit the open window: flush created-object tracking, record
	 * post-states, restore the global buffer, and queue the window as an
	 * undo entry for its conversation (windows that captured nothing queue
	 * nothing). In global-stack mode there is no queue: the window's native
	 * transaction is ended and its edits stay on the editor's undo stack as
	 * one Ctrl+Z-able step. No-op if no window is open.
	 */
	void CommitCaptureWindow();

	/**
	 * Abort the open window: restore the global buffer, then roll back every
	 * change captured in the window through the record store's validated
	 * restore. Nothing is queued. In global-stack mode the window's native
	 * transaction is instead undone in place via the editor's own undo
	 * (refused if a reinstance has poisoned the stack). No-op if no window
	 * is open.
	 *
	 * @return One report per record, in restore order; always empty in
	 *         global-stack mode.
	 */
	TArray<FAgentRecordRestoreReport> AbortCaptureWindow();

	/**
	 * Close and discard the open window without restoring anything and without
	 * queueing an entry (a tool-call scope destroyed without Complete or
	 * Abort). In global-stack mode the window's edits stay on the editor's
	 * undo stack inside the anchored range, so a later reject still reverts
	 * them. No-op if no window is open.
	 */
	void DiscardCaptureWindow();

	/** @return true while a capture window is open. */
	bool IsCaptureWindowOpen() const;

	/**
	 * Undo the newest committed entry for a conversation. Objects the user
	 * modified after the agent's change are skipped with a warning.
	 * Global-stack mode has no per-entry granularity: the editor's stack is
	 * undone all the way back to the anchor - interleaved user edits
	 * included, nothing is skipped - and the report array is empty.
	 *
	 * @param ConversationId Conversation whose newest entry is undone.
	 * @return Restore reports, or unset if the conversation has no entries
	 *         (in global-stack mode: owns no anchor).
	 */
	TOptional<TArray<FAgentRecordRestoreReport>> UndoLastEntry(const FString& ConversationId);

	/**
	 * Undo every committed entry for a conversation, newest first (a rejected
	 * pending-file decision). Objects the user modified after the agent's
	 * change are skipped with a warning. In global-stack mode the editor's
	 * stack is undone back to the anchor instead - interleaved user edits
	 * included, nothing is skipped.
	 *
	 * @param ConversationId Conversation whose entries are undone.
	 * @return Restore reports across all undone entries, in restore order;
	 *         always empty in global-stack mode.
	 */
	TArray<FAgentRecordRestoreReport> UndoAllEntries(const FString& ConversationId);

	/**
	 * Long package names touched by a conversation's committed entries, for
	 * pending-file reporting. In global-stack mode: the packages touched by
	 * the editor-stack transactions above the conversation's anchor.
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
	 * Number of committed undo entries for a conversation. Global-stack mode
	 * queues no entries, so this is always 0 there - even while the
	 * conversation owns a pending anchor.
	 *
	 * @param ConversationId Conversation to count entries for.
	 * @return Entry count.
	 */
	int32 GetEntryCount(const FString& ConversationId) const;

	/**
	 * Drop all committed entries for one conversation without restoring.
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
		TUniquePtr<FAgentUndoRecordStore> Records;
	};

	/**
	 * A position on the editor's global undo stack, recorded by the identity
	 * of the newest active transaction rather than by index: the transaction
	 * buffer trims its oldest transactions when over its memory budget, which
	 * silently shifts every absolute index. Resolved back to an
	 * active-transaction count at undo time.
	 */
	struct FGlobalStackMark
	{
		/** Newest active transaction at mark time; unset when the stack was empty. */
		TOptional<FGuid> NewestActiveTransactionId;
	};

	/** State that only exists while a capture window is open. */
	struct FOpenWindow
	{
		FString ConversationId;
		FString ToolCallName;
		/** Per-agent mode: capture machinery. Null in global-stack mode. */
		TUniquePtr<FAgentUndoRecordStore> Store;
		TUniquePtr<FAgentCreatedObjectTracker> Tracker;
		/** Global-stack mode: editor stack position when this window opened (for abort). */
		FGlobalStackMark WindowStartMark;
		/**
		 * Global-stack mode: a reinstance occurred while this window was open,
		 * so its transaction spans the reinstance and must not be flipped. A
		 * reinstance before the window poisons only the anchored range below
		 * it (bReinstancedSinceAnchor), not this window's own transaction.
		 */
		bool bReinstancedSinceOpen = false;
	};

	/**
	 * Global-stack mode bookkeeping. A single anchor is captured at the agent's
	 * first tool call; a reject undoes the editor's global buffer back to it.
	 * Unused in per-agent mode.
	 */
	struct FGlobalUndoAnchor
	{
		/** Editor stack position when the agent first acted; unset when nothing is pending. */
		TOptional<FGlobalStackMark> Mark;
		/** Conversation that established the anchor; only it rejects to the anchor. */
		FString OwnerConversationId;
		/** A reinstance was seen at/after the anchor; a flip-undo would be unsafe. */
		bool bReinstancedSinceAnchor = false;

		void Clear()
		{
			Mark.Reset();
			OwnerConversationId.Reset();
			bReinstancedSinceAnchor = false;
		}
	};

	/**
	 * Close the open window's capture machinery (tracker flush, transaction
	 * end, global-buffer restore) and hand back its record store.
	 */
	TUniquePtr<FAgentUndoRecordStore> CloseCaptureWindow();

	/** Active (non-undone) transaction count of the editor's global buffer; 0 if unavailable. */
	static int32 GetGlobalActiveTransactionCount();

	/** Mark the current top of the editor's active transactions. */
	static FGlobalStackMark TakeGlobalStackMark();

	/**
	 * Resolve a mark to the active-transaction count at/below it, immune to
	 * the buffer having trimmed old transactions (and shifted indices) since
	 * the mark was taken. A mark found in the undone (redo) region resolves
	 * to the current active count, so undoing to it is a no-op.
	 *
	 * @param Mark Mark to resolve.
	 * @return Active count to undo down to; unset (with a warning) when the
	 *         marked transaction is gone entirely - trimmed for memory or
	 *         discarded with the redo region - and no undo range can be
	 *         established safely.
	 */
	static TOptional<int32> ResolveGlobalStackMark(const FGlobalStackMark& Mark);

	/**
	 * Global-stack mode: undo the editor's global buffer back to TargetActiveCount.
	 * Refuses (logs a warning, undoes nothing) when a reinstance poisoned the
	 * range being undone - flipping a poisoned engine record could crash.
	 *
	 * @param TargetActiveCount Active-transaction count to stop undoing at.
	 * @param bReinstancedInRange A reinstance was seen inside the range being
	 *        undone: since the anchor for a reject, since the window opened for
	 *        an abort. The undo is refused when true.
	 * @return true if the undo ran to the target; false if it was refused or stalled.
	 */
	bool UndoGlobalTransactionsToIndex(int32 TargetActiveCount, bool bReinstancedInRange);

	/** Drop the oldest entries until the queue fits the byte budget. */
	void EnforceQueueBudget();

	/** Invoke the entries-changed callback for the given conversations. */
	void NotifyEntriesChanged(const TArray<FString>& ConversationIds);

	void HandleObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstances);
	void HandlePreBeginPIE(const bool bIsSimulating);
	void HandleMapChange(uint32 MapChangeFlags);
	void HandleMapOpened(const FString& Filename, bool bAsTemplate);
	void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);

	/** Capture/revert strategy, fixed at construction. */
	EAgentUndoMode Mode;

	/**
	 * Registered name of the capture buffer; the FName number part carries a
	 * per-instance serial so the string part is hashed once and every
	 * instance's name is unique. Per-agent mode only.
	 */
	FName BufferName;

	/**
	 * Capture buffer; its FTransactionBufferManager registration under
	 * BufferName is its only GC root, so it is used only while registered.
	 * Per-agent mode only.
	 */
	TObjectPtr<UAIAssistantAgentTransBuffer> Buffer;

	/** Open capture window, if any. */
	TUniquePtr<FOpenWindow> OpenWindow;

	/** Global-stack mode anchor; unused in per-agent mode. */
	FGlobalUndoAnchor GlobalAnchor;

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
