// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "DoodleScene.h"
#include "EditorState/WorldEditorState.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointerFwd.h"
#include "Templates/UnrealTemplate.h"
#include "DoodleLevelEditorState.generated.h"

class ILevelEditor;
class SLevelViewport;

namespace UE::Doodle
{

/** Temporarily enables capture for UDoodleLevelEditorState */
struct FDoodleLevelEditorStateCaptureScope
{
	UE_NONCOPYABLE(FDoodleLevelEditorStateCaptureScope);

	FDoodleLevelEditorStateCaptureScope();
	~FDoodleLevelEditorStateCaptureScope();

private:
	bool bPreviousValue;
};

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

	/** If set, the scene data that was stored. Unset means that there was no scene available when CaptureState() was called. */
	UPROPERTY()
	TOptional<FDoodleScene> Scene;

	/** Handle to when the level editor is created in case it's not available when restoring state */
	mutable FDelegateHandle OnLevelEditorCreatedDelegateHandle;
};

} // UE::Doodle
