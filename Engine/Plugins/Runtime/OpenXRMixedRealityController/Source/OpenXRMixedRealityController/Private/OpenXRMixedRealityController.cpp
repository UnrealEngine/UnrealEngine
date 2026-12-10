// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRMixedRealityController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OpenXRMixedRealityControllerModule"

static const FSoftObjectPath LeftControllerMesh(TEXT("/OpenXRMixedRealityController/Devices/MicrosoftMixedReality/Left/left_MicrosoftMixedRealityController.left_MicrosoftMixedRealityController"));
static const FSoftObjectPath RightControllerMesh(TEXT("/OpenXRMixedRealityController/Devices/MicrosoftMixedReality/Right/right_MicrosoftMixedRealityController.right_MicrosoftMixedRealityController"));

void FOpenXRMixedRealityControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXRMixedRealityControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

void FOpenXRMixedRealityControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/microsoft/motion_controller", &InteractionProfile));

	XrPath Hand = XR_NULL_PATH;
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &Hand));
	ControllerModels.Add(Hand, LeftControllerMesh);
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &Hand));
	ControllerModels.Add(Hand, RightControllerMesh);
}

bool FOpenXRMixedRealityControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (InteractionProfile == XR_NULL_PATH)
	{
		return false;
	}

	OutKeyPrefixes.Add("MixedReality");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);
	return true;
}

bool FOpenXRMixedRealityControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
{
	if (InInteractionProfile != InteractionProfile)
	{
		return false;
	}

	const FSoftObjectPath* Model = ControllerModels.Find(InDevicePath);
	if (!Model)
	{
		return false;
	}

	OutPath = *Model;
	return true;
}

void FOpenXRMixedRealityControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(LeftControllerMesh);
	OutPaths.Add(RightControllerMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRMixedRealityControllerModule, OpenXRMixedRealityController)
