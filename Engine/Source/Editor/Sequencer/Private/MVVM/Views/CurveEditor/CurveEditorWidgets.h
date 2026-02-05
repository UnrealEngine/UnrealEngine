// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class SCurveEditorPanel;
class SSequencerCurveEditor;

namespace UE::Sequencer
{
class SOldCurveTreeContent;

/** @see FSequencerCurveEditorPresenter */
struct FCurveEditorWidgets
{
	/** The curve editor widget containing the curve editor panel */
	TSharedRef<SSequencerCurveEditor> RootWidget;
	/** The curve editor panel. This is created and updated even if it is not currently visible. */
	TSharedRef<SCurveEditorPanel> CurveEditorPanel;
	
	/** 
	 * The tree content displayed inside CurveEditorPanel.
	 * TODO UE-363527: A CVar will be added to switch between this in the new linked filtering UI.
	 */
	TSharedRef<SOldCurveTreeContent> OldTreeContent;

	explicit FCurveEditorWidgets(
		const TSharedRef<SSequencerCurveEditor>& RootWidget, 
		const TSharedRef<SCurveEditorPanel>& CurveEditorPanel,
		const TSharedRef<SOldCurveTreeContent>& OldTreeContent
		)
		: RootWidget(RootWidget)
		, CurveEditorPanel(CurveEditorPanel)
		, OldTreeContent(OldTreeContent)
	{}
};
} // namespace UE::Sequencer
