// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstrainToolsRoot.h"

#include "ControlRigEditorStyle.h"
#include "SConstraintsEditionWidget_ConstrainPanel.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditMode/SControlRigSnapper.h"
#include "EditMode/SControlRigSpacePicker.h"
#include "Editor/Constraints/SConstraintsWidget.h"
#include "Misc/RigEditModeUtils.h"
#include "Misc/Tab/SInlineTabPanel.h"

#define LOCTEXT_NAMESPACE "SConstrainToolsRoot"

namespace UE::ControlRigEditor
{
void SConstrainToolsRoot::Construct(
	const FArguments& InArgs, FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
	)
{
	static_assert(
		static_cast<int32>(EConstrainTab::Spaces) == 0 && static_cast<int32>(EConstrainTab::Constraints) == 1 && static_cast<int32>(EConstrainTab::Snapper) == 2,
		"Open tab relies on this order. Update the code accordingly."
		);
	
	ChildSlot
	[
		SAssignNew(InlineTabs, SInlineTabPanel)
		.Tabs({
			FInlineTabArgs()
				.SetLabel(LOCTEXT("Spaces", "Spaces"))
				.SetContent(CreateSpacesContent(InOwningEditMode, InSelectionViewModel))
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Spaces")),
			
			FInlineTabArgs()
				.SetLabel(LOCTEXT("Constraints", "Constraints"))
				.SetContent(CreateConstraintsContent(InOwningEditMode, InSelectionViewModel))
				.SetOnTabSelected(FSimpleDelegate::CreateSP(this, &SConstrainToolsRoot::OnTabSelected_ConstraintsEditionWidget))
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Constraints")),
			
			FInlineTabArgs()
				.SetLabel(LOCTEXT("Snapper", "Snapper"))
				.SetContent(CreateSnapperContent())
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Snapper")),
		})
	];
}

void SConstrainToolsRoot::OpenTab(EConstrainTab InTab) const
{
	// The enumeration is declared in display order.
	InlineTabs->SwitchToTab(static_cast<int32>(InTab));
}

TSharedRef<SWidget> SConstrainToolsRoot::CreateSpacesContent(
	FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
	)
{
	using namespace UE::ControlRigEditor;
    const FInitialSpacePickerSelection InitialSelection = DetermineInitialSpacePickerSelection(InOwningEditMode);
	
	return SNew(SControlRigSpacePicker, InOwningEditMode, InSelectionViewModel)
		.InitiallyCollapsed(false)
		
		// If this widget is constructed when there is already a control rig selected, show that in the spaces initially.
		.Hierarchy(InitialSelection.Hierarchy)
		.Controls(InitialSelection.SelectedControls);
}

TSharedRef<SWidget> SConstrainToolsRoot::CreateConstraintsContent(
	FControlRigEditMode& InOwningMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
	)
{
	return SAssignNew(ConstrainsEditionWidget, SConstraintsEditionWidget_ConstrainPanel, InOwningMode, InSelectionViewModel)
		.InitiallyCollapsed(false);
}

TSharedRef<SWidget> SConstrainToolsRoot::CreateSnapperContent()
{
	return SNew(SControlRigSnapper);
}

void SConstrainToolsRoot::OnTabSelected_ConstraintsEditionWidget() const
{
	ConstrainsEditionWidget->RefreshConstraintList();
}
}

#undef LOCTEXT_NAMESPACE