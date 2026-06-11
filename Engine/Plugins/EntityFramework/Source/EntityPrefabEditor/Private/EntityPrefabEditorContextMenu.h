// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityPrefabEditorMenuContext.h" // UEntityPrefabEditorMenuContext::FViewportClickInformation
#include "LevelEditorMenuContext.h"
#include "Templates/SharedPointer.h"

class FName;
class FEntityPrefabToolkit;
struct FTypedElementHandle;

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
	static FName GetContextMenuName();
};
