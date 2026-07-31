// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstrainToolsRoot.h"

#include "ControlRigEditorStyle.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditMode/SControlRigSnapper.h"
#include "EditMode/Settings/ConstraintsTabRestoreState.h"
#include "Editor/Constraints/Commands/ConstraintsCommandBinder.h"
#include "Editor/Constraints/ConstraintsApp.h"
#include "Editor/Constraints/SConstraintsWidget.h"
#include "Framework/Commands/UICommandList.h"
#include "Misc/RigEditModeUtils.h"
#include "Misc/Tab/SInlineTabPanel.h"
#include "SConstraintsEditionWidget_ConstrainPanel.h"
#include "SpacePicker/Views/SRigLevelEditorSpacePicker.h"

#define LOCTEXT_NAMESPACE "SConstrainToolsRoot"

namespace UE::ControlRigEditor
{
void SConstrainToolsRoot::Construct(
	const FArguments& InArgs,
	FControlRigEditMode& InOwningEditMode,
	const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel,
	FConstraintVisualizationManager& InVisualizationManager
	)
{
	static_assert(
		static_cast<int32>(EControlRigConstrainTab::Spaces) == 0
		&& static_cast<int32>(EControlRigConstrainTab::Constraints) == 1
		&& static_cast<int32>(EControlRigConstrainTab::Snapper) == 2,
		"Open tab relies on this order. Update the code accordingly."
		);

	OnTabSelectedDelegate = InArgs._OnTabSelected;
	CommandList = InArgs._CommandList;

	// Owns the constraints editor (view models and command binder); kept alive for the lifetime of this widget.
	App = MakeUnique<FConstraintsApp>(FConstraintsAppArgs(InOwningEditMode, InSelectionViewModel, InVisualizationManager));

	// Link the constraints commands into the root command list so OnKeyDown (which processes the root list) reaches them.
	// Append stores weak references both ways, so this self-cleans when the app (and its binder) is destroyed.
	if (CommandList)
	{
		CommandList->Append(App->GetCommandBinder().GetCommandList());
	}

	ChildSlot
	[
		SAssignNew(InlineTabs, SInlineTabPanel)
		.Tabs({
			FInlineTabArgs()
				.SetLabel(LOCTEXT("Spaces", "Spaces"))
				.SetContent(CreateSpacesContent(InOwningEditMode, InSelectionViewModel))
				.SetOnTabSelected(FSimpleDelegate::CreateSP(this, &SConstrainToolsRoot::BroadcastOnTabSelected, EControlRigConstrainTab::Spaces))
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Spaces")),

			FInlineTabArgs()
				.SetLabel(LOCTEXT("Constraints", "Constraints"))
				.SetContent(CreateConstraintsContent(InOwningEditMode, InSelectionViewModel))
				.SetOnTabSelected(FSimpleDelegate::CreateSP(this, &SConstrainToolsRoot::OnTabSelected_ConstraintsEditionWidget))
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Constraints")),
			
			FInlineTabArgs()
				.SetLabel(LOCTEXT("Snapper", "Snapper"))
				.SetContent(CreateSnapperContent())
				.SetOnTabSelected(FSimpleDelegate::CreateSP(this, &SConstrainToolsRoot::BroadcastOnTabSelected, EControlRigConstrainTab::Snapper))
				.SetIcon(FSlateIcon(FControlRigEditorStyle::Get().GetStyleSetName(), "ControlRig.Constrain.Snapper")),
		})
	];
}

void SConstrainToolsRoot::OpenTab(EControlRigConstrainTab InTab) const
{
	// The enumeration is declared in display order.
	InlineTabs->SwitchToTab(static_cast<int32>(InTab));
}

FReply SConstrainToolsRoot::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (CommandList && CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

TSharedRef<SWidget> SConstrainToolsRoot::CreateSpacesContent(FControlRigEditMode& InOwningEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel)
{
	using namespace UE::ControlRigEditor;
	const FInitialSpacePickerSelection InitialSelection = DetermineInitialSpacePickerSelection(InOwningEditMode);

	return SNew(SRigLevelEditorSpacePicker, InOwningEditMode, InSelectionViewModel)
		.InitialSelection(InitialSelection.WeakHierarchyToControlsMap);
}

static TAutoConsoleVariable<bool> CVarUseNewConstraintsWidget(TEXT("ControlRig.UseNewConstraintsWidget"), true, TEXT("Whether to use the new constraints widget UI"));

TSharedRef<SWidget> SConstrainToolsRoot::CreateConstraintsContent(
	FControlRigEditMode& InOwningMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
	)
{
	return SNew(SWidgetSwitcher)
		.WidgetIndex_Lambda([]{ return CVarUseNewConstraintsWidget.GetValueOnAnyThread() ? 1 : 0; })

		+SWidgetSwitcher::Slot()
		[
			SAssignNew(ConstrainsEditionWidget, SConstraintsEditionWidget_ConstrainPanel, InOwningMode, InSelectionViewModel)
			.InitiallyCollapsed(false)
		]

		+SWidgetSwitcher::Slot()
		[
			App->GetViews().ConstraintsEditionWidget
		];
}

TSharedRef<SWidget> SConstrainToolsRoot::CreateSnapperContent()
{
	return SNew(SControlRigSnapper);
}

void SConstrainToolsRoot::OnTabSelected_ConstraintsEditionWidget() const
{
	ConstrainsEditionWidget->RefreshConstraintList();
	BroadcastOnTabSelected(EControlRigConstrainTab::Constraints);
}
}

#undef LOCTEXT_NAMESPACE