// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EditorViewportClient.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityPrefabEditorMenuContext.generated.h"

class FEntityPrefabToolkit;

namespace verse
{
	class component;
	class entity;
}

/**
 * Menu context for the prefab editor's context menu, opened from the viewport or the outliner. Extend the menu with
 * UToolMenus::ExtendMenu(FEntityPrefabEditorContextMenu::GetContextMenuName()) and read this with FindContext. Hide or disable
 * entries that change the prefab when bIsEditingEnabled is false.
 */
UCLASS(MinimalAPI)
class UEntityPrefabEditorMenuContext : public UObject
{
	GENERATED_BODY()
public:
	TWeakPtr<FEntityPrefabToolkit> Toolkit;

	/** False when the prefab is not open for Edit, e.g. a cooked prefab. */
	bool bIsEditingEnabled = false;

	/** The selection when the menu opened. */
	TArray<TWeakObjectPtr<verse::entity>> SelectedEntities;
	TArray<TWeakObjectPtr<verse::component>> SelectedComponents;

	/** Removed entities and components have no live object, so they are not in the arrays above. */
	bool bHasRemovedEntitiesSelected = false;
	bool bHasRemovedComponentsSelected = false;

	// Holds information about the click for things like focusing on a point, or if we want to
	// allow for spawning entities at or moving them to the clicked location. 
	// Note, though, that the clicked location will frequently be inaccurate because many entities
	// don't have physics for us to hit.
	struct FViewportClickInformation : public FViewportClick
	{
		FViewportClickInformation(const FSceneView* View, FEditorViewportClient* ViewportClient, FKey InKey, EInputEvent InEvent, int32 X, int32 Y)
			: FViewportClick(View, ViewportClient, InKey, InEvent, X, Y) {}

		// The element we got out of any hitproxy that we might have hit. Will
		// be invalid if we didn't hit a hitproxy.
		FTypedElementHandle HitProxyElement;
	};

	/** Set when the menu was opened from the viewport, null from the outliner. */
	TSharedPtr<FViewportClickInformation> ClickInfo;
};