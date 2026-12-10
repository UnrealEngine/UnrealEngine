// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRViveCosmosController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"
#include "IOpenXRHMDModule.h"
#include "IOpenXRHMD.h"
#include "IXRTrackingSystem.h"
#include "Engine/Engine.h"

#define LOCTEXT_NAMESPACE "OpenXRViveCosmosControllerModule"

static const FSoftObjectPath LeftControllerMesh(TEXT("/OpenXRViveCosmosController/Devices/HTCViveCosmos/Left/left_HTCViveCosmosController.left_HTCViveCosmosController"));
static const FSoftObjectPath RightControllerMesh(TEXT("/OpenXRViveCosmosController/Devices/HTCViveCosmos/Right/right_HTCViveCosmosController.right_HTCViveCosmosController"));

void FOpenXRViveCosmosControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXRViveCosmosControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

void FOpenXRViveCosmosControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/htc/vive_cosmos_controller", &InteractionProfile));

	XrPath Hand = XR_NULL_PATH;
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &Hand));
	ControllerModels.Add(Hand, LeftControllerMesh);
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &Hand));
	ControllerModels.Add(Hand, RightControllerMesh);
}

bool FOpenXRViveCosmosControllerModule::GetOptionalExtensions(TArray<const ANSICHAR*>& OutExtensions)
{
	OutExtensions.Add(XR_HTC_VIVE_COSMOS_CONTROLLER_INTERACTION_EXTENSION_NAME);
	return true;
}

bool FOpenXRViveCosmosControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (InteractionProfile == XR_NULL_PATH)
	{
		return false;
	}

	const IOpenXRHMD* OpenXRHMD = GEngine && GEngine->XRSystem.IsValid() ? GEngine->XRSystem->GetIOpenXRHMD() : nullptr;
	const bool bCoreProfile = OpenXRHMD && OpenXRHMD->IsOpenXRAPIVersionMet(EOpenXRAPIVersion::V_1_1);
	if (!bCoreProfile && !IOpenXRHMDModule::Get().IsExtensionEnabled(XR_HTC_VIVE_COSMOS_CONTROLLER_INTERACTION_EXTENSION_NAME))
	{
		return false;
	}

	OutKeyPrefixes.Add("ViveCosmos");
	OutPaths.Add(InteractionProfile);
	OutHasHaptics.Add(true);
	return true;
}

bool FOpenXRViveCosmosControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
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

void FOpenXRViveCosmosControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(LeftControllerMesh);
	OutPaths.Add(RightControllerMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRViveCosmosControllerModule, OpenXRViveCosmosController)
