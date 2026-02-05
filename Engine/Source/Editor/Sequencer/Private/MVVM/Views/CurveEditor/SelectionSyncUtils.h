// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointerFwd.h"

class FCurveEditor;
class SCurveEditorTree;

namespace UE::Sequencer
{
class FSequencerSelection;

/** Updates SCurveEditorTree to have the same selection as InSelection */
void SyncSelection(
	const TSharedPtr<FSequencerSelection>& InSelection, 
	const TSharedRef<FCurveEditor>& InCurveEditorModel, 
	const TSharedRef<SCurveEditorTree>& InCurveEditorTreeView
	);
} // namespace UE::Sequencer
