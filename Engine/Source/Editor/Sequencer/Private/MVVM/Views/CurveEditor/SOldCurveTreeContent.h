// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "STemporarilyFocusedSpinBox.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FCurveEditor;
class FSequencer;
class FTabManager;
class SCurveEditorTree;
class SCurveEditorTreeFilterStatusBar;
class USequencerSettings;

namespace UE::Sequencer
{
/**
 * Curve Editor tree content before 5.8. 
 * 
 * This widget will be removed in the future. 
 * For now, it is used to get the legacy UI looks (see UE-363527)
 */
class SOldCurveTreeContent : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SOldCurveTreeContent){}
		/** Explicit tab manager to use, otherwise uses the global tab manager */
		SLATE_ARGUMENT(TSharedPtr<FTabManager>, TabManager)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs, const TSharedRef<FSequencer> InSequencer, const TSharedRef<FCurveEditor>& InCurveEditor);
	
	/** Sets keyboard focus to the search box. */
	void FocusSearchBox();
	/** Sets keyboard focus to the play time display. */
	void FocusPlayTimeDisplay();
	
	/** Syncs the tree view's selection to that of Sequencer. */
	void SyncSelection();
	
	const TSharedPtr<SCurveEditorTree>& GetCurveEditorTreeView() const { return CurveEditorTreeView; }
	
private:
	
	/** The owning Sequencer instance that the Curve Editor is being displayed for. */
	TWeakPtr<FSequencer> WeakSequencer;
	/** The curve editor being displayed. */
	TSharedPtr<FCurveEditor> CurveEditor;
	
	/** Curve editor tree widget */
	TSharedPtr<SCurveEditorTree> CurveEditorTreeView;
	/** Filter Status Bar */
	TSharedPtr<SCurveEditorTreeFilterStatusBar> CurveEditorTreeFilterStatusBar;
	/** The current playback time display. */
	TSharedPtr<STemporarilyFocusedSpinBox<double>> PlayTimeDisplay;
	/** The search widget for filtering curves in the Curve Editor tree. */
	TSharedPtr<SWidget> CurveEditorSearchBox;
	
	TSharedRef<SWidget> MakeTreeContent(const TSharedRef<FCurveEditor>& InCurveEditor);
	TSharedRef<SWidget> MakeFooter(const FArguments& InArgs, const TSharedRef<FSequencer> InSequencer);
	
	USequencerSettings* GetSequencerSettings() const;
	
	EVisibility GetPopoutTransportControlsVisibility() const;
};
} // namespace UE::Sequencer
