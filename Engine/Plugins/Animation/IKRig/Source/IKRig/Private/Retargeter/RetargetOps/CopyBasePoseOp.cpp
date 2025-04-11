// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/RetargetOps/CopyBasePoseOp.h"

bool FIKRetargetCopyBasePoseOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& Log)
{
	bIsInitialized = true;
	return true;
}

FIKRetargetOpSettingsBase* FIKRetargetCopyBasePoseOp::GetSettings()
{
	return &Settings;
}

void FIKRetargetCopyBasePoseOp::SetSettings(const FIKRetargetOpSettingsBase* InSettings)
{
	Settings = *reinterpret_cast<const FIKRetargetCopyBasePoseOpSettings*>(InSettings);
}

const UScriptStruct* FIKRetargetCopyBasePoseOp::GetSettingsType() const
{
	return FIKRetargetCopyBasePoseOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetCopyBasePoseOp::GetType() const
{
	return FIKRetargetCopyBasePoseOp::StaticStruct();
}

const UClass* FIKRetargetCopyBasePoseOp::GetControllerType() const
{
	return UIKRetargetCopyBasePoseController::StaticClass();
}

FIKRetargetCopyBasePoseOpSettings UIKRetargetCopyBasePoseController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetCopyBasePoseOpSettings*>(OpToControl->GetSettings());
}

void UIKRetargetCopyBasePoseController::SetSettings(FIKRetargetCopyBasePoseOpSettings InSettings)
{
	OpToControl->SetSettings(&InSettings);
}
