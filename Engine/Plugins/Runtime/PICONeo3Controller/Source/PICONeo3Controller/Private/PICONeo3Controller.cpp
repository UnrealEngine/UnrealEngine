// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PICONeo3Controller.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

static const FSoftObjectPath LeftControllerMesh(TEXT("/PICONeo3Controller/Devices/PicoNeo3/Left/left_PicoNeo3Controller.left_PicoNeo3Controller"));
static const FSoftObjectPath RightControllerMesh(TEXT("/PICONeo3Controller/Devices/PicoNeo3/Right/right_PicoNeo3Controller.right_PicoNeo3Controller"));

void FPICONeo3ControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FPICONeo3ControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

bool FPICONeo3ControllerModule::GetRequiredExtensions(TArray<const ANSICHAR*>& OutExtensions)
{
	OutExtensions.Add("XR_BD_controller_interaction");
	return true;
}

void FPICONeo3ControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/bytedance/pico_neo3_controller", &InteractionProfile));

	XrPath Hand = XR_NULL_PATH;
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &Hand));
	ControllerModels.Add(Hand, LeftControllerMesh);
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &Hand));
	ControllerModels.Add(Hand, RightControllerMesh);
}

bool FPICONeo3ControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (InteractionProfile == XR_NULL_PATH)
	{
		return false;
	}

	OutKeyPrefixes.Add("PICONeo3");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);
	return true;
}

bool FPICONeo3ControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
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

void FPICONeo3ControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(LeftControllerMesh);
	OutPaths.Add(RightControllerMesh);
}

IMPLEMENT_MODULE(FPICONeo3ControllerModule, PICONeo3Controller)
