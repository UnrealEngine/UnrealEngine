// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoModeNodeBuilder.h"

#include "ControlRigEditorStyle.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor/Constraints/Commands/CommandTooltipUtils.h"
#include "Editor/Constraints/Commands/ControlRigConstraintsCommands.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintsAutoModeViewModel.h"
#include "Styling/AppStyle.h"
#include "UObject/Class.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ConstraintAutoModeCustomization"

namespace UE::ControlRigEditor
{
namespace AutoModeDetail
{
/** The icon for an auto mode: parent / child hierarchy icons, the looping icon for the cyclic modes, otherwise a placeholder. */
static const FSlateBrush* GetModeBrush(EConstraintSelectionAutoMode InMode)
{
	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Update this location");
	const FControlRigEditorStyle& Style = FControlRigEditorStyle::Get();
	switch (InMode)
	{
		case EConstraintSelectionAutoMode::None:
			return Style.GetBrush("ControlRig.Constraints.NoneAutoMode");
		case EConstraintSelectionAutoMode::AutoChild:
			return Style.GetBrush("ControlRig.Constraints.AutoChildAutoMode");
		case EConstraintSelectionAutoMode::AutoParent:
			return Style.GetBrush("ControlRig.Constraints.AutoParentAutoMode");
		case EConstraintSelectionAutoMode::Cycle:
			return Style.GetBrush("ControlRig.Constraints.CycleAutoMode");
		default:
			return FAppStyle::GetDefaultBrush();
	}
}

/** The command that activates an auto mode, used to surface its keyboard shortcut in the mode button's tooltip. */
static TSharedPtr<FUICommandInfo> GetModeCommand(EConstraintSelectionAutoMode InMode)
{
	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Update this location");
	const FControlRigConstraintsCommands& Commands = FControlRigConstraintsCommands::Get();
	switch (InMode)
	{
		case EConstraintSelectionAutoMode::None:
			return Commands.SetAutoModeNone;
		case EConstraintSelectionAutoMode::AutoChild:
			return Commands.SetAutoChild;
		case EConstraintSelectionAutoMode::AutoParent:
			return Commands.SetAutoParent;
		case EConstraintSelectionAutoMode::Cycle:
			return Commands.SetAutoCycle;
		default:
			return nullptr;
	}
}
}

FAutoModeNodeBuilder::FAutoModeNodeBuilder(const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel)
	: AutoModeViewModel(InAutoModeViewModel)
{
}

FName FAutoModeNodeBuilder::GetName() const
{
	return TEXT("AutoMode");
}

void FAutoModeNodeBuilder::GenerateHeaderRowContent(FDetailWidgetRow& WidgetRow)
{
	TSharedRef<SSegmentedControl<EConstraintSelectionAutoMode>> ModePanel =
		SNew(SSegmentedControl<EConstraintSelectionAutoMode>)
		.Value(this, &FAutoModeNodeBuilder::GetActiveMode)
		.OnValueChanged(this, &FAutoModeNodeBuilder::OnModeChanged);

	// One icon button per auto mode, in declaration order.
	const UEnum* ModeEnum = StaticEnum<EControlRigEditor_ConstraintSelectionAutoMode>();
	const auto AddMode = [ModeEnum, &ModePanel](EConstraintSelectionAutoMode InMode)
	{
		const int32 Index = ModeEnum->GetIndexByValue(static_cast<int64>(InMode));

		// Tooltip shows the display name on the first line and the enum entry's doc comment on the following lines.
		const FText DisplayName = ModeEnum->GetDisplayNameTextByIndex(Index);
		const FText Description = ModeEnum->GetToolTipTextByIndex(Index);
		const FText ToolTip = Description.IsEmpty()
			? DisplayName
			: FText::Format(LOCTEXT("AutoModeTooltipFormat", "{0}\n{1}"), DisplayName, Description);

		ModePanel->AddSlot(InMode)
		.Icon(AutoModeDetail::GetModeBrush(InMode))
		.ToolTipWidget(CreateToolTip(ToolTip, AutoModeDetail::GetModeCommand(InMode)));
	};

	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Update this location");
	AddMode(EConstraintSelectionAutoMode::None);
	AddMode(EConstraintSelectionAutoMode::AutoChild);
	AddMode(EConstraintSelectionAutoMode::AutoParent);
	AddMode(EConstraintSelectionAutoMode::Cycle);

	ModePanel->RebuildChildren();

	const FText Label = LOCTEXT("AutoModeLabel", "Auto Mode");
	WidgetRow
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(Label)
	]
	.ValueContent()
	.MaxDesiredWidth(0)
	[
		ModePanel
	]
	.FilterString(Label);
}

EConstraintSelectionAutoMode FAutoModeNodeBuilder::GetActiveMode() const
{
	return AutoModeViewModel->GetAutoMode();
}

void FAutoModeNodeBuilder::OnModeChanged(EConstraintSelectionAutoMode InMode)
{
	AutoModeViewModel->SetAutoMode(InMode);
}
}

#undef LOCTEXT_NAMESPACE
