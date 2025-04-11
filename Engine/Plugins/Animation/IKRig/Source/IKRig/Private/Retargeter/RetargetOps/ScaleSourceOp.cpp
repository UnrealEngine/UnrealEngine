// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/RetargetOps/ScaleSourceOp.h"

bool FIKRetargetScaleSourceOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& Log)
{
	bIsInitialized = true;
	return true;
}

FIKRetargetOpSettingsBase* FIKRetargetScaleSourceOp::GetSettings()
{
	return &Settings;
}

void FIKRetargetScaleSourceOp::SetSettings(const FIKRetargetOpSettingsBase* InSettings)
{
	Settings = *reinterpret_cast<const FIKRetargetScaleSourceOpSettings*>(InSettings);
}

const UScriptStruct* FIKRetargetScaleSourceOp::GetSettingsType() const
{
	return FIKRetargetScaleSourceOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetScaleSourceOp::GetType() const
{
	return FIKRetargetScaleSourceOp::StaticStruct();
}

const UClass* FIKRetargetScaleSourceOp::GetControllerType() const
{
	return UIKRetargetScaleSourceController::StaticClass();
}

FIKRetargetScaleSourceOpSettings UIKRetargetScaleSourceController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetScaleSourceOpSettings*>(OpToControl->GetSettings());
}

void UIKRetargetScaleSourceController::SetSettings(FIKRetargetScaleSourceOpSettings InSettings)
{
	OpToControl->SetSettings(&InSettings);
}
