// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigStickySelectionFilterExtension.h"

#include "Sequencer/ControlRigParameterTrackEditor.h"

bool UControlRigStickySelectionFilterExtension::IsPerformingSelectionThatShouldClearStickySelection(const ISequencer& InSequencer)
{
	const FControlRigParameterTrackEditor* Editor = FControlRigParameterTrackEditor::CurrentEditor;
	return Editor && Editor->IsDoingSelection();
}
