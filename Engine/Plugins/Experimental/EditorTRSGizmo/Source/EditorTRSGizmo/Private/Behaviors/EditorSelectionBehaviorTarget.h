// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Editor.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"

class FEditorViewportClient;
class IEditorViewportClientProxy;

/**
 * 
 */
class FEditorSelectionBehaviorTarget : public IClickBehaviorTarget
{
public:
	explicit FEditorSelectionBehaviorTarget(FEditorViewportClient* InEditorViewportClient);

	//~ Begin IModifierToggleBehaviorTarget
	virtual void OnUpdateModifierState(int InModifierID, bool bInIsOn) override;
	//~ End IModifierToggleBehaviorTarget

	//~ Begin IClickBehaviorTarget
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;
	//~ End IClickBehaviorTarget

protected:
	TArray<FEditorModeID> GetUnsupportedModes();

	bool IsCurrentModeSupported();

	FEditorModeTools* ModeTools;

	FInputDeviceState InputState;

	IEditorViewportClientProxy* EditorViewportClientProxy;
};
