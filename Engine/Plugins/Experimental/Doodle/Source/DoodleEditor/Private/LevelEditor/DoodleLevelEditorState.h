// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "DoodleScene.h"
#include "EditorState/WorldEditorState.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointerFwd.h"
#include "DoodleLevelEditorState.generated.h"

class ILevelEditor;
class SLevelViewport;

namespace UE::Doodle
{

UCLASS()
class UDoodleLevelEditorState : public UWorldDependantEditorState
{
	GENERATED_BODY()

protected:
	//~ Begin UEditorState
	virtual FText GetCategoryText() const override;
	virtual FOperationResult CaptureState() override;
	virtual FOperationResult RestoreState() const override;
	//~ End UEditorState

private:
	/** Restores the canvas state of the level editor viewport with the scene data stored in this state */
	void RestoreCanvasState(TSharedPtr<ILevelEditor> InLevelEditor) const;

	/** Applies the captured scene to the canvas open in the given viewport, or resets the canvas if scene is unset. */
	void ApplyScene(TSharedPtr<SLevelViewport> InLevelViewport) const;

	/** Opens the doodle canvas with the scene data applied */
	UFUNCTION(CallInEditor, Category="Doodle")
	void OpenDoodleCanvas();

	/** If set, the scene data that was stored. Unset means that there was no scene available when CaptureState() was called. */
	UPROPERTY()
	TOptional<FDoodleScene> Scene;

	/** Whether to automatically open the canvas on restore state */
	UPROPERTY(EditAnywhere, Category="Doodle")
	bool bOpenCanvas = false;

	/** Handle to when the level editor is created in case it's not available when restoring state */
	mutable FDelegateHandle OnLevelEditorCreatedDelegateHandle;
};

} // UE::Doodle
