// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"

#include "AIAssistantTypes.h"

namespace UE::AIAssistant
{

/**
 * RAII scope for a single tool call.
 *
 * Returned by IAgentStagingBackend::BeginToolCall before a tool executes. The
 * backend snapshots whatever pre-call state it needs when the scope is created;
 * the caller invokes Complete() after the tool succeeds (and after dirty packages
 * have been saved) to attribute the call's file changes and refresh the pending
 * file list. Destroying the scope without calling Complete() discards the call's
 * attribution without affecting anything already staged.
 */
class IToolCallScope
{
public:
	virtual ~IToolCallScope() = default;

	/** Attribute this tool call's file changes. Must be called on the game thread. */
	virtual void Complete() = 0;
};

/**
 * Backend that captures, lists, reverts, and accepts the agent's file changes —
 * the "staging area" the user inspects before keeping or discarding agent work.
 *
 * FWebApplication owns exactly one backend and drives it through this interface,
 * so the concrete implementation (sandbox, source control, ...) is swappable and
 * selectable by configuration. Implementations communicate pending file list
 * updates back to FWebApplication via the OnUpdatePendingFileList callback they
 * are constructed with. All methods run on the game thread.
 */
class IAgentStagingBackend
{
public:
	virtual ~IAgentStagingBackend() = default;

	/** Short identifier for this backend (e.g. "Sandbox", "SourceControl"); for logs and tests. */
	virtual FName GetBackendName() const = 0;

	/**
	 * Begin a tool call for a conversation.
	 *
	 * Ensures whatever backing storage the backend uses exists for the conversation
	 * and snapshots pre-call state. On success, returns a scope whose Complete()
	 * attributes the call's changes. On failure, returns an error; the caller must
	 * propagate it without executing the tool. A backend that is enabled but has
	 * nothing to stage (e.g. source control disabled) returns a no-op scope so the
	 * tool still runs.
	 */
	virtual TValueOrError<TUniquePtr<IToolCallScope>, FString> BeginToolCall(
		const FString& ToolCallName,
		const TOptional<FString>& ToolCallId,
		const FString& ConversationId) = 0;

	/**
	 * Handle a pending file accept/reject decision from the user. Accept drops the
	 * conversation's changes from the staging area (leaving them on disk); reject
	 * reverts them to their pre-agent state.
	 */
	virtual void OnPendingFileDecision(const FOnPendingFileDecisionOptions& Options) = 0;

	/** Reset all conversation and backend state. */
	virtual void Reset() = 0;
};

} // namespace UE::AIAssistant
