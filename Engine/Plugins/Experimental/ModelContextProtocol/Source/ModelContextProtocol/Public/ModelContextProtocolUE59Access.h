// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 additions to the MCP server (not in //UE6/Main; listed in Engine/Extras/UE59/ports/mcp.md): the parts other
// modules of the plugin use (client configuration writers, the editor module's restart tool, the job library).

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

namespace UE::ModelContextProtocol::UE59
{
	/** Whether a client of this process's running server on Port must send "Authorization: Bearer <token>" (MCP-14). False
	 *  when this process serves nothing on Port. */
	MODELCONTEXTPROTOCOL_API bool IsTokenRequiredForClients(uint32 Port);

	// ---- MCP-10: partial output and progress of a job ----

	/** The job whose tool call is being started on this thread right now (empty outside start_job). A tool that answers
	 *  later reads it while it starts and keeps it, so its output reaches the job. */
	MODELCONTEXTPROTOCOL_API FString GetCurrentJobId();

	/** Appends text to a running job's output (what get_job and wait_job return). Any thread. False when no such job runs. */
	MODELCONTEXTPROTOCOL_API bool AppendJobOutput(const FString& JobId, const FString& Text);

	/** Sets a running job's progress (Total <= 0: unknown) and message. Any thread. False when no such job runs. */
	MODELCONTEXTPROTOCOL_API bool SetJobProgress(const FString& JobId, double Progress, double Total, const FString& Message);
}
