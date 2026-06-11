// Copyright Epic Games, Inc. All Rights Reserved.

#include "CardLayoutCvar.h"
#include "HAL/IConsoleManager.h"

namespace UE::Editor::SceneGraph
{
	static bool bEnableCardLayout = false;
	static FAutoConsoleVariableRef CVarEnableCardLayout(
		TEXT("SceneGraph.EnableCardLayout"),
		bEnableCardLayout,
		TEXT("Enables the cardlayout for scene graph.")
	);
	
	bool IsCardlayoutEnabled()
	{
		return bEnableCardLayout;
	}

	static bool bEnableBulkEdit = true;
	static FAutoConsoleVariableRef CVarEnableMultiSelect(
		TEXT("SceneGraph.EnableBulkEdit"),
		bEnableBulkEdit,
		TEXT("Enables bulk editing workflows for scene graph.")
	);

	bool IsBulkEditWorkflowEnabled()
	{
		return bEnableBulkEdit;
	}
}
