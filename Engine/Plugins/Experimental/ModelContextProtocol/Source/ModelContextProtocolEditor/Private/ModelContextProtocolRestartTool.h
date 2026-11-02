// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 (MCP-11): the restart_editor MCP tool. 5.9-only file (not in //UE6/Main).

#pragma once

namespace UE::ModelContextProtocol::UE59
{
	/** Adds restart_editor to the MCP module's top-level tools (editor only). */
	void RegisterRestartTool();

	/** Removes it again. */
	void UnregisterRestartTool();
}
