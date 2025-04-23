// Copyright Epic Games, Inc. All Rights Reserved.

#include "Retargeter/RetargetOps/RetargetPoseOp.h"

const UClass* FIKRetargetPoseOpSettings::GetControllerType() const
{
	return UIKRetargetPoseController::StaticClass();
}

void FIKRetargetPoseOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	// copy all properties
	static TArray<FName> PropertiesToIgnore = {};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetPoseOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

bool FIKRetargetPoseOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& Log)
{
	// TODO cache the retarget pose in the processor 
	bIsInitialized = true;
	return true;
}

void FIKRetargetPoseOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	// TODO update/switch to current retarget pose
	// TODO apply pose to output pose
}

FIKRetargetOpSettingsBase* FIKRetargetPoseOp::GetSettings()
{
	return &Settings;
}

void FIKRetargetPoseOp::SetSettings(const FIKRetargetOpSettingsBase* InSettings)
{
	Settings.CopySettingsAtRuntime(InSettings);
}

const UScriptStruct* FIKRetargetPoseOp::GetSettingsType() const
{
	return FIKRetargetPoseOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetPoseOp::GetType() const
{
	return FIKRetargetPoseOp::StaticStruct();
}

FIKRetargetPoseOpSettings UIKRetargetPoseController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetPoseOpSettings*>(OpSettingsToControl);
}

void UIKRetargetPoseController::SetSettings(FIKRetargetPoseOpSettings InSettings)
{
	reinterpret_cast<FIKRetargetPoseOpSettings*>(OpSettingsToControl)->CopySettingsAtRuntime(&InSettings);
}

