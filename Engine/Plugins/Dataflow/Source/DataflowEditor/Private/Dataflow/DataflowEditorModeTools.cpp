// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowEditorModeTools.h"

#include "Dataflow/DataflowEditorPreviewSceneBase.h"
#include "Dataflow/DataflowSceneSelection.h"
#include "Selection.h"


FDataflowEditorModeTools::FDataflowEditorModeTools(const TWeakPtr<FDataflowPreviewSceneBase>& InScenePtr)
	: FAssetEditorModeManager()
	, ScenePtr(InScenePtr)
{
	// FEditorModeTools subscribes itself to the process-wide SelectNoneEvent in
	// its constructor. Sever that here so a "Select None" fired from any other
	// editor cannot clear the Dataflow selection.
	USelection::SelectNoneEvent.RemoveAll(this);
}

FString FDataflowEditorModeTools::GetReferencerName() const
{
	return TEXT("FDataflowEditorModeTools");
}

USelection* FDataflowEditorModeTools::GetSelectedActors() const
{
	if (const TSharedPtr<FDataflowPreviewSceneBase> Scene = ScenePtr.Pin())
	{
		return Scene->GetSelection().GetActorSelection();
	}
	return nullptr;
}

USelection* FDataflowEditorModeTools::GetSelectedObjects() const
{
	if (const TSharedPtr<FDataflowPreviewSceneBase> Scene = ScenePtr.Pin())
	{
		return Scene->GetSelection().GetObjectSelection();
	}
	return nullptr;
}

USelection* FDataflowEditorModeTools::GetSelectedComponents() const
{
	if (const TSharedPtr<FDataflowPreviewSceneBase> Scene = ScenePtr.Pin())
	{
		return Scene->GetSelection().GetComponentSelection();
	}
	return nullptr;
}

UTypedElementSelectionSet* FDataflowEditorModeTools::GetEditorSelectionSet() const
{
	if (const TSharedPtr<FDataflowPreviewSceneBase> Scene = ScenePtr.Pin())
	{
		return Scene->GetSelection().GetElementSelectionSet();
	}
	return nullptr;
}
