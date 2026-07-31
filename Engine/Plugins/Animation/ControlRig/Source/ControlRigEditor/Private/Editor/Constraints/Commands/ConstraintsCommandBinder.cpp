// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsCommandBinder.h"

#include "ControlRigConstraintsCommands.h"
#include "Editor/Constraints/ViewModels/Creation/ActorPickingViewModel.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintCreationViewModel.h"
#include "Editor/Constraints/ViewModels/ConstraintsViewModels.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintsAutoModeViewModel.h"

namespace UE::ControlRigEditor
{
FConstraintsCommandBinder::FConstraintsCommandBinder(const FConstraintsViewModels& InViewModels)
	: CreationViewModel(InViewModels.CreationViewModel)
	, AutoModeViewModel(InViewModels.AutoModeViewModel)
	, ActorPickingViewModel(InViewModels.ActorPickingViewModel)
	, CommandList(MakeShared<FUICommandList>())
{
	const FControlRigConstraintsCommands& Commands = FControlRigConstraintsCommands::Get();
	CommandList->MapAction(Commands.SwapChildrenAndParent,
		FExecuteAction::CreateSP(CreationViewModel, &FConstraintCreationViewModel::SwapChildrenAndParent),
		FCanExecuteAction::CreateSP(CreationViewModel, &FConstraintCreationViewModel::CanSwapChildrenAndParent)
		);
	CommandList->MapAction(Commands.CreateConstraint,
		FExecuteAction::CreateSP(CreationViewModel, &FConstraintCreationViewModel::CreateConstraintFromChildren),
		FCanExecuteAction::CreateSP(CreationViewModel, &FConstraintCreationViewModel::CanCreateConstraintFromChildren)
		);
	CommandList->MapAction(Commands.PickChildrenFromSelection,
		FExecuteAction::CreateSP(ActorPickingViewModel, &FActorPickingViewModel::PickChildrenFromSelection)
		);
	CommandList->MapAction(Commands.PickParentFromSelection,
		FExecuteAction::CreateSP(ActorPickingViewModel, &FActorPickingViewModel::PickParentFromSelection)
		);

	const auto MapAutoMode = [this](const TSharedPtr<FUICommandInfo>& InCommand, EConstraintSelectionAutoMode InMode)
	{
		CommandList->MapAction(InCommand,
			FExecuteAction::CreateSP(AutoModeViewModel, &FConstraintsAutoModeViewModel::SetAutoMode, InMode),
			FCanExecuteAction(),
			FIsActionChecked::CreateSP(AutoModeViewModel, &FConstraintsAutoModeViewModel::IsAutoMode, InMode)
			);
	};

	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Map the new auto mode command below.");
	MapAutoMode(Commands.SetAutoModeNone, EConstraintSelectionAutoMode::None);
	MapAutoMode(Commands.SetAutoChild, EConstraintSelectionAutoMode::AutoChild);
	MapAutoMode(Commands.SetAutoParent, EConstraintSelectionAutoMode::AutoParent);
	MapAutoMode(Commands.SetAutoCycle, EConstraintSelectionAutoMode::Cycle);
}
}
