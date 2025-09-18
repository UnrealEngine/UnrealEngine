// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FControlRigEditMode;

namespace UE::ControlRigEditor
{
class FRigSelectionViewModel;
class SConstraintsEditionWidget_ConstrainPanel;
class SInlineTabPanel;

enum class EConstrainTab : uint8
{
	Spaces,
	Constraints,
	Snapper
};
	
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
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel);

	/** Opens the specified tab. */
	void OpenTab(EConstrainTab InTab) const;
	
private:

	/** Manages the tabs. */
	TSharedPtr<SInlineTabPanel> InlineTabs;
	
	/** The widget for editing constraints. */
	TSharedPtr<SConstraintsEditionWidget_ConstrainPanel> ConstrainsEditionWidget;

	TSharedRef<SWidget> CreateSpacesContent(FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel);
	TSharedRef<SWidget> CreateConstraintsContent(FControlRigEditMode& InOwningMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel);
	TSharedRef<SWidget> CreateSnapperContent();

	/** Refreshes the list when we switch to the tab. */
	void OnTabSelected_ConstraintsEditionWidget() const;
};
}
