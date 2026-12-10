// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRViveController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OpenXRViveControllerModule"

static const FSoftObjectPath ControllerMesh(TEXT("/OpenXRViveController/Devices/HTCVive/HTCViveController.HTCViveController"));

void FOpenXRViveControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXRViveControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

void FOpenXRViveControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/htc/vive_controller", &InteractionProfile));

	XrPath Hand = XR_NULL_PATH;
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &Hand));
	ControllerModels.Add(Hand, ControllerMesh);
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &Hand));
	ControllerModels.Add(Hand, ControllerMesh);
}

bool FOpenXRViveControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (InteractionProfile == XR_NULL_PATH)
	{
		return false;
	}

	OutKeyPrefixes.Add("Vive");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);
	return true;
}

bool FOpenXRViveControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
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

void FOpenXRViveControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(ControllerMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRViveControllerModule, OpenXRViveController)
