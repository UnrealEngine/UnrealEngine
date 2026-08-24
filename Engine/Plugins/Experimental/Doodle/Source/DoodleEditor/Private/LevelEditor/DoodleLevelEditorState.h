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

public:
	/** Whether a scene was captured. Unset means no canvas was open when this state was captured, not that the drawing is empty. */
	bool HasScene() const
	{
		return Scene.IsSet();
	}

	/** Whether restoring this state also opens the canvas */
	bool ShouldOpenCanvasOnRestore() const
	{
		return bOpenCanvas;
	}

	/** Opens the doodle canvas in the active level viewport and applies this state's scene */
	void OpenCanvas() const;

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
