// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsAutoModeViewModel.h"

#include "EditMode/ControlRigEditModeSettings.h"

namespace UE::ControlRigEditor
{
FConstraintsAutoModeViewModel::FConstraintsAutoModeViewModel()
	: AutoMode(UControlRigEditModeSettings::Get()->LastUIStates.ConstraintsEditionState.LastAutoMode)
{}

void FConstraintsAutoModeViewModel::SetAutoMode(EConstraintSelectionAutoMode InNewMode)
{
	AutoMode = InNewMode;

	UControlRigEditModeSettings* Settings = UControlRigEditModeSettings::Get();
	Settings->LastUIStates.ConstraintsEditionState.LastAutoMode = InNewMode;
	Settings->SaveConfig();

	OnAutoModeChangedDelegate.Broadcast();
}

void FConstraintsAutoModeViewModel::ToggleCycle()
{
	SetAutoMode(IsAutoMode(EConstraintSelectionAutoMode::Cycle)
		? EConstraintSelectionAutoMode::None
		: EConstraintSelectionAutoMode::Cycle);
}
}
