// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat (MCP-29): UE6 moved FViewportCursorLocation and FViewportClick into the EditorViewport module (UE6 CL 55639942).
// In 5.9 they remain in UnrealEd; this header forwards to EditorViewportClient.h at UE6's include path.

#pragma once

#include "EditorViewportClient.h"
