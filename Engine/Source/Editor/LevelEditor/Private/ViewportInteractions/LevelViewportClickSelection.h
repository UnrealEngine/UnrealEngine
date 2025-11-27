// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportClient.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "LevelViewportClickSelection.generated.h"

#define UE_API LEVELEDITOR_API

/**
 * Left-mouse click in level editor viewport, for elements selection
 */
UCLASS(MinimalAPI)
class ULevelViewportClickSelection : public UViewportClickInteraction
{
	GENERATED_BODY()

public:
	UE_API ULevelViewportClickSelection();

protected:
	UE_API virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
};

/**
 * Right-mouse click in level editor viewport, for selecting + summoning context menu
 */
UCLASS(MinimalAPI)
class ULevelViewportClickContextMenu : public ULevelViewportClickSelection
{
	GENERATED_BODY()

public:
	UE_API ULevelViewportClickContextMenu();
};

/**
 * Left-mouse double click
 */
UCLASS(MinimalAPI)
class ULevelViewportDoubleClick : public ULevelViewportClickSelection
{
	GENERATED_BODY()

public:
	UE_API ULevelViewportDoubleClick();

	virtual EInputEvent GetMouseEvent() const override
	{
		return IE_DoubleClick;
	}
};

#undef UE_API
