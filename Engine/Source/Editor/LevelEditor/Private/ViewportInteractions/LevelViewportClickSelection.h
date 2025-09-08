// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorViewportClient.h"
#include "ViewportInteractions/ViewportClickInteraction.h"
#include "LevelViewportClickSelection.generated.h"

/**
 * Left-mouse click in level editor viewport, for elements selection
 */
UCLASS()
class LEVELEDITOR_API ULevelViewportClickSelection : public UViewportClickInteraction
{
	GENERATED_BODY()

public:
	ULevelViewportClickSelection();

protected:
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
};

/**
 * Right-mouse click in level editor viewport, for selecting + summoning context menu
 */
UCLASS()
class LEVELEDITOR_API ULevelViewportClickContextMenu : public ULevelViewportClickSelection
{
	GENERATED_BODY()

public:
	ULevelViewportClickContextMenu();
};

/**
 * Left-mouse double click
 */
UCLASS()
class LEVELEDITOR_API ULevelViewportDoubleClick : public ULevelViewportClickSelection
{
	GENERATED_BODY()

public:
	ULevelViewportDoubleClick();

	virtual EInputEvent GetMouseEvent() const override
	{
		return IE_DoubleClick;
	}
};
