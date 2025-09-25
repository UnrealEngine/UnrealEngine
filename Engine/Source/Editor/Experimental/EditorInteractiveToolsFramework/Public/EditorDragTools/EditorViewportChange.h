// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/UnrealEdTypes.h"
#include "EditorDragToolBehaviorTarget.h"

class FCanvas;
class FEditorViewportClient;
class FLevelEditorViewportClient;
class FSceneView;

class FEditorViewportChange : public FEditorDragToolBehaviorTarget
{
public:
	explicit FEditorViewportChange(FEditorViewportClient* InEditorViewportClient);
	virtual void Render(const FSceneView* View, FCanvas* Canvas, EViewInteractionState InInteractionState) override;

	//~ Begin IViewportClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnDragStart(const FInputDeviceRay& InPressPos) override;
	virtual void OnDrag(const FInputDeviceRay& InDragPos) override;
	virtual void OnDragEnd(const FInputDeviceRay& InReleasePos) override;
	//~ End IViewportClickDragBehaviorTarget

private:
	ELevelViewportType GetDesiredViewportType() const;
	FText GetDesiredViewportTypeText() const;

	FVector2D ViewOptionOffset;
};
