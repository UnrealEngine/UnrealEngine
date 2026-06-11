// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Framework/TypedElementHandle.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "EditorViewportClient.h"

#include "EntityPrefabEditorMenuContext.generated.h"

class FEntityPrefabToolkit;

// Menu context used by the context menu in the prefab editor
UCLASS()
class UEntityPrefabEditorMenuContext : public UObject
{
	GENERATED_BODY()
public:
	TWeakPtr<FEntityPrefabToolkit> Toolkit;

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
	TSharedPtr<FViewportClickInformation> ClickInfo;
};