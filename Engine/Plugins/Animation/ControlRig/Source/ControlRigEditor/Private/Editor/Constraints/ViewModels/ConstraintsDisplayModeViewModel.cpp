// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsDisplayModeViewModel.h"

#include "EditMode/ControlRigEditModeSettings.h"

namespace UE::ControlRigEditor
{
FConstraintsDisplayModeViewModel::FConstraintsDisplayModeViewModel()
	: DisplayMode(UControlRigEditModeSettings::Get()->LastUIStates.ConstraintsEditionState.LastDisplayMode)
{}

void FConstraintsDisplayModeViewModel::SetDisplayMode(EConstraintsDisplayMode InNewMode)
{
	DisplayMode = InNewMode;
	
	UControlRigEditModeSettings* Settings = UControlRigEditModeSettings::Get();
	Settings->LastUIStates.ConstraintsEditionState.LastDisplayMode = InNewMode;
	Settings->SaveConfig();
	
	OnDisplayModeChangedDelegate.Broadcast();
}
}
