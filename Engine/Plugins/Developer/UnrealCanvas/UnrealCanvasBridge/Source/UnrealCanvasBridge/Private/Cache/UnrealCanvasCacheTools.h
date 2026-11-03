// Copyright Epic Games, Inc. All Rights Reserved.
//
// MCP tools for the Unreal Canvas asset conversion cache. The web side calls
// ConvertArtifact speculatively when a generation lands, so the punch's first
// native view is a cache hit instead of a synchronous import.

#pragma once

#include "UnrealCanvasMCPToolMacro.h"
#include "UnrealCanvasToolList.h"

DECLARE_UNREALCANVAS_MCP_TOOL_ASYNC(FUnrealCanvasConvertArtifactTool, "ConvertArtifact");

namespace UE::UnrealCanvasBridge
{
	void AddCacheTools(FUnrealCanvasToolList& OutTools);
}
