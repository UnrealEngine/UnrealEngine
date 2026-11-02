// Copyright Epic Games, Inc. All Rights Reserved.

// UE 5.9 compat (MCP-29): UE6 moved FViewportHoverTarget (5.8 has no FViewportHoverEffects) into the EditorViewport module (UE6 CL 55639942).
// In 5.9 it remains in UnrealEd; this header forwards to LevelEditorViewport.h at UE6's include path.

#pragma once

#include "LevelEditorViewport.h"
