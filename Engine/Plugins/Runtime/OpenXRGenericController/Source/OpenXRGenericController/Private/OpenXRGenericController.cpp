// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRGenericController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"
#include "IOpenXRHMDModule.h"

#define LOCTEXT_NAMESPACE "OpenXRGenericControllerModule"

void FOpenXRGenericControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXRGenericControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

bool FOpenXRGenericControllerModule::GetOptionalExtensions(TArray<const ANSICHAR*>& OutExtensions)
{
	OutExtensions.Add(XR_KHR_GENERIC_CONTROLLER_EXTENSION_NAME);
	return true;
}

bool FOpenXRGenericControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (!IOpenXRHMDModule::Get().IsExtensionEnabled(XR_KHR_GENERIC_CONTROLLER_EXTENSION_NAME))
	{
		return false;
	}

	XrPath Path = XR_NULL_PATH;
	if (!XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/khr/generic_controller", &Path)))
	{
		return false;
	}

	OutKeyPrefixes.Add("OpenXRGenericController");
	OutPaths.Add(Path);
	OutHasHaptics.Add(true);
	return true;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRGenericControllerModule, OpenXRGenericController)
