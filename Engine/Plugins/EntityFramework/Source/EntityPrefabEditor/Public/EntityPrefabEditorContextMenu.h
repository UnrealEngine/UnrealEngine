// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityPrefabEditorMenuContext.h" // UEntityPrefabEditorMenuContext::FViewportClickInformation
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FEntityPrefabToolkit;

/**
 * Like FLevelEditorContextMenu, this is a collection of static functions for creating a 
 * right-click context menu.
 */
class FEntityPrefabEditorContextMenu
{

public:
	static void SummonMenuInViewport(
		TSharedRef<FEntityPrefabToolkit> Toolkit,
		TSharedPtr<UEntityPrefabEditorMenuContext::FViewportClickInformation> ClickInfo);

	static void RegisterMenuIfNeeded();

	// The name is used as an identifier to generate this menu
	static ENTITYPREFABEDITOR_API FName GetContextMenuName();
};
