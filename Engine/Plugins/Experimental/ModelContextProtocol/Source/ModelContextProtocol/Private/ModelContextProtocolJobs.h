// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-10): a job API for tool calls that outlast a client's timeout. 5.9-only file (not in //UE6/Main).

#pragma once

#include "IModelContextProtocolTool.h"
#include "Templates/Function.h"

namespace UE::ModelContextProtocol::UE59
{
	/** Resolves a tool like call_tool does: a toolset tool when ToolsetName is set, else a top-level MCP tool. */
	using FResolveJobToolDelegate = TFunction<TSharedPtr<IModelContextProtocolTool>(const FString& ToolsetName, const FString& ToolName)>;

	/**
	 * Registers start_job, get_job, wait_job, cancel_job and list_jobs through Register (the adapter's meta-tool registration).
	 * start_job takes call_tool's arguments (toolset_name, tool_name, arguments), starts the call and returns a job id at once.
	 * wait_job waits up to timeout_seconds (at most 100) and returns the status rather than an error when the job is still
	 * running. Finished jobs are kept for 30 minutes. Job ids are not bound to a session, so they survive proxy reconnects.
	 */
	/** Cancels running jobs and pending waits and drops every job (called when the server stops). */
	void CancelAllJobs();

	void RegisterJobTools(const TFunction<void(const TSharedRef<IModelContextProtocolTool>&)>& Register, FResolveJobToolDelegate Resolve);
}
