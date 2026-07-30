// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include "AIAssistantAgentUndoManager.h"
#include "AIAssistantStagingBackend.h"

namespace UE::AIAssistant
{

/**
 * Staging backend that adds a per-agent undo queue around an optional
 * file-level backend.
 *
 * Each tool call runs inside a capture window: its object edits are recorded
 * as reinstancing-safe records instead of entering the editor's undo queue.
 * When the tool succeeds, the window commits as an undo entry for the call's
 * conversation; when it fails (scope Abort), the window's changes are rolled
 * back.
 *
 * The pending file list shows the union of both layers: the wrapped backend's
 * files merged with the packages touched by the conversation's committed undo
 * entries. Pending-file decisions resolve per layer: accept stops tracking;
 * reject rolls back through the wrapped file-level backend when one exists
 * (it owns disk state), otherwise by undoing all of the conversation's
 * entries through the record store.
 *
 * A tool call is never blocked by the undo queue: if a capture window cannot
 * open (e.g. a user transaction is active), the call runs without rollback
 * for that window and the degradation is logged.
 *
 * Instances must be created via MakeShared (scopes hold a weak reference to
 * survive backend teardown during an in-flight tool call).
 */
class FAgentUndoStagingBackend final
	: public IAgentStagingBackend
	, public TSharedFromThis<FAgentUndoStagingBackend>
{
public:
	/**
	 * Construct the decorator.
	 *
	 * @param InInnerBackend File-level backend to wrap; may be null when no
	 *        file-level staging is enabled.
	 * @param InMode Undo capture/revert strategy for the wrapped undo manager.
	 *        Defaults to the safe per-agent stack; production passes the
	 *        CVar-derived mode explicitly.
	 */
	explicit FAgentUndoStagingBackend(
		TSharedPtr<IAgentStagingBackend> InInnerBackend,
		EAgentUndoMode InMode = EAgentUndoMode::PerAgentStack);
	virtual ~FAgentUndoStagingBackend() override;

	/** @return The undo manager owning the capture windows and queues. */
	FAgentUndoManager& GetUndoManager();

	//~ Begin IAgentStagingBackend Interface.
	virtual FName GetBackendName() const override;
	virtual TValueOrError<TUniquePtr<IToolCallScope>, FString> BeginToolCall(
		const FString& ToolCallName,
		const TOptional<FString>& ToolCallId,
		const FString& ConversationId) override;
	virtual void OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options) override;
	virtual void SetOnUpdatePendingFileList(
		FOnUpdatePendingFileList InOnUpdatePendingFileList) override;
	virtual TArray<FPendingFileMetadata> GetPendingFiles(
		const FString& ConversationId) const override;
	virtual void Reset() override;
	//~ End IAgentStagingBackend Interface.

private:
	class FScope;

	/**
	 * Files touched by the conversation's committed undo entries: the packages
	 * of the recorded objects, mapped to their files on disk.
	 */
	TArray<FPendingFileMetadata> GetOwnPendingFiles(const FString& ConversationId) const;

	/** Emit the merged (inner + own) pending file list for a conversation. */
	void EmitPendingFileList(const FString& ConversationId);

	/** Wrapped file-level backend; may be null. */
	TSharedPtr<IAgentStagingBackend> InnerBackend;

	/** Sink pending-file-list updates are emitted through; may be null. */
	FOnUpdatePendingFileList OnUpdatePendingFileList;

	/** Owns capture windows, queues, and lifecycle subscriptions. */
	TUniquePtr<FAgentUndoManager> UndoManager;
};

} // namespace UE::AIAssistant
