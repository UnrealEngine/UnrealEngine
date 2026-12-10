// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRValveIndexController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OpenXRValveIndexControllerModule"

static const FSoftObjectPath LeftControllerMesh(TEXT("/OpenXRValveIndexController/Devices/ValveIndex/Left/left_ValveIndexController.left_ValveIndexController"));
static const FSoftObjectPath RightControllerMesh(TEXT("/OpenXRValveIndexController/Devices/ValveIndex/Right/right_ValveIndexController.right_ValveIndexController"));

void FOpenXRValveIndexControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXRValveIndexControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

void FOpenXRValveIndexControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/valve/index_controller", &InteractionProfile));

	XrPath Hand = XR_NULL_PATH;
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &Hand));
	ControllerModels.Add(Hand, LeftControllerMesh);
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &Hand));
	ControllerModels.Add(Hand, RightControllerMesh);
}

bool FOpenXRValveIndexControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (InteractionProfile == XR_NULL_PATH)
	{
		return false;
	}

	OutKeyPrefixes.Add("ValveIndex");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);
	return true;
}

bool FOpenXRValveIndexControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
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

void FOpenXRValveIndexControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(LeftControllerMesh);
	OutPaths.Add(RightControllerMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRValveIndexControllerModule, OpenXRValveIndexController)
