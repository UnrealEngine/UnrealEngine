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
	UE_API virtual void BuildBehaviors() override;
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
	
protected:
	UE_API virtual void BuildBehaviors() override;
};

/**
 * Set the pivot based on click, for various meta-interactions
 */
UCLASS(MinimalAPI)
class ULevelViewportSetPivot : public ULevelViewportClickSelection
{
	GENERATED_BODY()

public:
	UE_API ULevelViewportSetPivot();
	
protected:
	UE_API virtual void BuildBehaviors() override;
	
	UE_API virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) override;
};

UCLASS(MinimalAPI)
class ULevelViewportDoubleClickBehavior : public UViewportClickBehavior
{
	GENERATED_BODY()

protected:
	UE_API virtual TOptional<FInputCapturePriority> GetCapturePriority(UE::Editor::ViewportInteractions::EInputStage Stage, const FInputDeviceState& InputState) const;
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
	
protected:
	UE_API virtual void BuildBehaviors() override; 
};

#undef UE_API
