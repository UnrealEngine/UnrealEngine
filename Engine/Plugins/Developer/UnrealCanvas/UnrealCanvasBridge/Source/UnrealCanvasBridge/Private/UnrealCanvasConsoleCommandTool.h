// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UnrealCanvasMCPToolMacro.h"
#include "UnrealCanvasToolList.h"

/**
 * MCP tool: runs one console command as typed in the editor's console, and returns what it printed and what was logged
 * while it ran.
 * Tool name: RunConsoleCommand
 */
DECLARE_UNREALCANVAS_MCP_TOOL(FUnrealCanvasRunConsoleCommandTool, "RunConsoleCommand");

namespace UE::UnrealCanvasBridge
{
	void AddConsoleCommandTools(FUnrealCanvasToolList& OutTools);
}
