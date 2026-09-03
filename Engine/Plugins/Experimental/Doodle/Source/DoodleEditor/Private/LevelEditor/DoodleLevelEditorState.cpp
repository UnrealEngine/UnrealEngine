// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleLevelEditorState.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "SLevelViewport.h"
#include "Viewport/DoodleEditorViewportFunctions.h"

#define LOCTEXT_NAMESPACE "DoodleLevelEditorState"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Determines whether execution is currently in capture scope */
bool GCaptureScope = false;

FLevelEditorModule& GetLevelEditorModule()
{
	return FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
}

} // Anonymous namespace
} // Private

FDoodleLevelEditorStateCaptureScope::FDoodleLevelEditorStateCaptureScope()
	: bPreviousValue(Private::GCaptureScope)
{
	Private::GCaptureScope = true;
}

FDoodleLevelEditorStateCaptureScope::~FDoodleLevelEditorStateCaptureScope()
{
	Private::GCaptureScope = bPreviousValue;
}

FText UDoodleLevelEditorState::GetCategoryText() const
{
	return LOCTEXT("CategoryText", "Doodle");
}

UEditorState::FOperationResult UDoodleLevelEditorState::CaptureState()
{
	if (!Private::GCaptureScope)
	{
		return FOperationResult(FOperationResult::Skipped, LOCTEXT("CaptureStateSkipped_OutOfScope", "Doodle drawing not captured. Outside of Doodle Level Editor State Capture Scope."));
	}

	const TSharedPtr<ILevelEditor> LevelEditor = Private::GetLevelEditorModule().GetFirstLevelEditor();
	if (!LevelEditor.IsValid())
	{
		return FOperationResult(FOperationResult::Failure, LOCTEXT("CaptureStateFailure_NoLevelEditor", "Level editor not found"));
	}

	TSharedPtr<SLevelViewport> LevelViewport = LevelEditor->GetActiveViewportInterface();
	if (!LevelViewport.IsValid())
	{
		return FOperationResult(FOperationResult::Failure, LOCTEXT("CaptureStateFailure_NoActiveViewport", "No active viewport"));
	}

	if (const FDoodleScene* FoundScene = FindViewportScene(LevelViewport))
	{
		Scene = *FoundScene;
		return FOperationResult(FOperationResult::Success);
	}

	// We should not fail capturing state if a scene is not found.
	Scene.Reset();
	return FOperationResult(FOperationResult::Skipped, LOCTEXT("CaptureStateSkipped_NoDrawing", "Doodle scene not found"));
}

UEditorState::FOperationResult UDoodleLevelEditorState::RestoreState() const
{
	FLevelEditorModule& LevelEditorModule = Private::GetLevelEditorModule();

	if (TSharedPtr<ILevelEditor> LevelEditor = LevelEditorModule.GetFirstLevelEditor())
	{
		RestoreCanvasState(LevelEditor);
	}
	else if (!OnLevelEditorCreatedDelegateHandle.IsValid())
	{
		OnLevelEditorCreatedDelegateHandle = LevelEditorModule.OnLevelEditorCreated().AddUObject(this, &UDoodleLevelEditorState::RestoreCanvasState);
	}

	return FOperationResult(FOperationResult::Success);
}

void UDoodleLevelEditorState::RestoreCanvasState(TSharedPtr<ILevelEditor> InLevelEditor) const
{
	if (OnLevelEditorCreatedDelegateHandle.IsValid())
	{
		Private::GetLevelEditorModule().OnLevelEditorCreated().Remove(OnLevelEditorCreatedDelegateHandle);
		OnLevelEditorCreatedDelegateHandle.Reset();
	}

	if (!InLevelEditor.IsValid())
	{
		return;
	}

	TSharedPtr<SLevelViewport> LevelViewport = InLevelEditor->GetActiveViewportInterface();
	if (!LevelViewport.IsValid())
	{
		return;
	}

	OpenViewportCanvas(LevelViewport);
	ApplyScene(LevelViewport);
}

void UDoodleLevelEditorState::ApplyScene(TSharedPtr<SLevelViewport> InLevelViewport) const
{
	ModifyViewportScene(InLevelViewport, LOCTEXT("RestoreDoodle", "Restore Doodle Scene"),
		[&Scene=Scene](FDoodleScene& OutScene)->bool
		{
			if (Scene.IsSet())
			{
				OutScene = *Scene;
			}
			else
			{
				FDoodleViewBox ViewBox = MoveTemp(OutScene.ViewBox);
				OutScene = FDoodleScene();
				OutScene.ViewBox = MoveTemp(ViewBox);
			}
			OutScene.MarkDirty(); // Generate a new change id for the scene.
			return true;
		}, /*bTransact*/false);
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE
