// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HPMotionController.h"
#include "InputCoreTypes.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "HPMotionControllerModule"

static const FSoftObjectPath LeftControllerMesh(TEXT("/HPMotionController/Devices/HPMixedReality/Left/left_HPMixedRealityController.left_HPMixedRealityController"));
static const FSoftObjectPath RightControllerMesh(TEXT("/HPMotionController/Devices/HPMixedReality/Right/right_HPMixedRealityController.right_HPMixedRealityController"));

void FHPMotionControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FHPMotionControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

bool FHPMotionControllerModule::GetRequiredExtensions(TArray<const ANSICHAR*>& OutExtensions)
{
	// XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME is defined in openxr.h starting with 1.0.10
	OutExtensions.Add(XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME);
	return true;
}

void FHPMotionControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XrResult Result = xrStringToPath(InInstance, "/interaction_profiles/hp/mixed_reality_controller", &InteractionProfile);
	check(XR_SUCCEEDED(Result));

	XrPath Path;
	Result = xrStringToPath(InInstance, "/user/hand/left", &Path);
	check(XR_SUCCEEDED(Result));
	ControllerModels.Add(Path, LeftControllerMesh);

	Result = xrStringToPath(InInstance, "/user/hand/right", &Path);
	check(XR_SUCCEEDED(Result));
	ControllerModels.Add(Path, RightControllerMesh);
}

bool FHPMotionControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	OutKeyPrefixes.Add("HPMixedRealityController");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);

	return true;
}

bool FHPMotionControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
{
	if (InInteractionProfile == InteractionProfile)
	{
		OutPath = ControllerModels[InDevicePath];
		return true;
	}

	return false;
}

void FHPMotionControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(LeftControllerMesh);
	OutPaths.Add(RightControllerMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FHPMotionControllerModule, HPMotionController)
