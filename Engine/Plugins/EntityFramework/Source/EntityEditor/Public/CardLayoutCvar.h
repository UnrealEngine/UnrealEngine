// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::Editor::SceneGraph
{
	// Cvar flag to disable card layout
	// Use: SceneGraph.EnableCardLayout=false
	ENTITYEDITOR_API bool IsCardlayoutEnabled();

	ENTITYEDITOR_API bool IsBulkEditWorkflowEnabled();
}
