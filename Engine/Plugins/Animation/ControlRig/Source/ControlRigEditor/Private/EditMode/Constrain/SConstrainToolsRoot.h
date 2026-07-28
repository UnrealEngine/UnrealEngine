// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Editor/Constraints/ConstraintsApp.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FControlRigEditMode;
class FUICommandList;
enum class EControlRigConstrainTab : uint8;

namespace UE::ControlRigEditor
{
class FConstraintVisualizationManager;
class FRigSelectionViewModel;
class SConstraintsEditionWidget_ConstrainPanel;
class SInlineTabPanel;

DECLARE_DELEGATE_OneParam(FOnTabSelected, EControlRigConstrainTab);
	
/**
 * Coordinator widget that contains
 * - SControlRigSnapper
 * - SRigSpacePickerWidget
 * - SConstraintsEditionWidget
 * and ranges them under a tab-like structure.
 */
class SConstrainToolsRoot : public SCompoundWidget
{
public:
	
	SLATE_BEGIN_ARGS(SConstrainToolsRoot){}
		/** Invoked when one of the named tabs is selected. */
		SLATE_EVENT(FOnTabSelected, OnTabSelected)
		/** The root command list this widget processes; the constraints command binder is linked into it. */
		SLATE_ARGUMENT(TSharedPtr<FUICommandList>, CommandList)
	SLATE_END_ARGS()

	void Construct(
		const FArguments& InArgs,
		FControlRigEditMode& InOwningEditMode,
		const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel,
		FConstraintVisualizationManager& InVisualizationManager
		);

	/** Opens the specified tab. */
	void OpenTab(EControlRigConstrainTab InTab) const;

	//~ Begin SWidget Interface
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	//~ End SWidget Interface

private:

	/** Manages the tabs. */
	TSharedPtr<SInlineTabPanel> InlineTabs;

	/** The widget for editing constraints. */
	TSharedPtr<SConstraintsEditionWidget_ConstrainPanel> ConstrainsEditionWidget;

	/** Invoked when one of the named tabs is selected. */
	FOnTabSelected OnTabSelectedDelegate;

	/** Owns the constraints editor (view models and command binder). Kept here so it stays alive for this widget's lifetime. */
	TUniquePtr<FConstraintsApp> App;

	/** The root command list this widget processes (the edit mode toolkit's); the app's command binder is linked into it. */
	TSharedPtr<FUICommandList> CommandList;

	TSharedRef<SWidget> CreateSpacesContent(FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel);
	TSharedRef<SWidget> CreateConstraintsContent(FControlRigEditMode& InOwningMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel);
	TSharedRef<SWidget> CreateSnapperContent();

	/** Refreshes the list when we switch to the tab. */
	void OnTabSelected_ConstraintsEditionWidget() const;
	/** Invoked when one of the named tabs is selected. */
	void BroadcastOnTabSelected(EControlRigConstrainTab ControlRigConstrainTab) const { OnTabSelectedDelegate.ExecuteIfBound(ControlRigConstrainTab); }
};
}
