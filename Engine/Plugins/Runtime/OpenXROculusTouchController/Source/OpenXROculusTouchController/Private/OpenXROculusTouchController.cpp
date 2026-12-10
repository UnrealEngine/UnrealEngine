// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXROculusTouchController.h"
#include "OpenXRCore.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OpenXROculusTouchControllerModule"

static const FSoftObjectPath GoControllerMesh(TEXT("/OpenXROculusTouchController/Devices/OculusGo/OculusGoController.OculusGoController"));
static const FSoftObjectPath TouchLeftMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch/Left/left_OculusTouchController.left_OculusTouchController"));
static const FSoftObjectPath TouchRightMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch/Right/right_OculusTouchController.right_OculusTouchController"));
static const FSoftObjectPath TouchV2LeftMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch_v2/Left/left_OculusTouch_v2Controller.left_OculusTouch_v2Controller"));
static const FSoftObjectPath TouchV2RightMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch_v2/Right/right_OculusTouch_v2Controller.right_OculusTouch_v2Controller"));
static const FSoftObjectPath TouchV3LeftMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch_v3/Left/left_OculusTouch_v3Controller.left_OculusTouch_v3Controller"));
static const FSoftObjectPath TouchV3RightMesh(TEXT("/OpenXROculusTouchController/Devices/OculusTouch_v3/Right/right_OculusTouch_v3Controller.right_OculusTouch_v3Controller"));

void FOpenXROculusTouchControllerModule::StartupModule()
{
	RegisterOpenXRExtensionModularFeature();
}

void FOpenXROculusTouchControllerModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);
}

void FOpenXROculusTouchControllerModule::PostCreateInstance(XrInstance InInstance)
{
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/oculus/touch_controller", &TouchProfile));
	XR_ENSURE(xrStringToPath(InInstance, "/interaction_profiles/oculus/go_controller", &GoProfile));
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/left", &LeftHand));
	XR_ENSURE(xrStringToPath(InInstance, "/user/hand/right", &RightHand));
}

bool FOpenXROculusTouchControllerModule::GetInteractionProfiles(XrInstance InInstance, TArray<FString>& OutKeyPrefixes, TArray<XrPath>& OutPaths, TArray<bool>& OutHasHaptics)
{
	if (TouchProfile == XR_NULL_PATH || GoProfile == XR_NULL_PATH)
	{
		return false;
	}

	OutKeyPrefixes.Add("OculusTouch");
	OutPaths.Add(TouchProfile);
	OutHasHaptics.Add(true);

	OutKeyPrefixes.Add("OculusGo");
	OutPaths.Add(GoProfile);
	OutHasHaptics.Add(false);
	return true;
}

void FOpenXROculusTouchControllerModule::PostGetSystem(XrInstance InInstance, XrSystemId InSystem)
{
	XrSystemProperties Properties;
	Properties.type = XR_TYPE_SYSTEM_PROPERTIES;
	Properties.next = nullptr;
	if (XR_ENSURE(xrGetSystemProperties(InInstance, InSystem, &Properties)))
	{
		SystemName = UTF8_TO_TCHAR(Properties.systemName);
	}
}

bool FOpenXROculusTouchControllerModule::GetControllerModel(XrInstance InInstance, XrPath InInteractionProfile, XrPath InDevicePath, FSoftObjectPath& OutPath)
{
	if (InDevicePath != LeftHand && InDevicePath != RightHand)
	{
		return false;
	}

	// Oculus Quest platforms use different Touch controllers, but share the same interaction profile
	const bool bLeft = InDevicePath == LeftHand;
	if (SystemName == TEXT("Oculus Quest"))
	{
		OutPath = bLeft ? TouchV2LeftMesh : TouchV2RightMesh;
		return true;
	}
	if (SystemName == TEXT("Oculus Quest2"))
	{
		OutPath = bLeft ? TouchV3LeftMesh : TouchV3RightMesh;
		return true;
	}
	if (InInteractionProfile == TouchProfile)
	{
		OutPath = bLeft ? TouchLeftMesh : TouchRightMesh;
		return true;
	}
	if (InInteractionProfile == GoProfile)
	{
		OutPath = GoControllerMesh;
		return true;
	}
	return false;
}

void FOpenXROculusTouchControllerModule::GetControllerModelsForCooking(TArray<FSoftObjectPath>& OutPaths)
{
	OutPaths.Add(GoControllerMesh);
	OutPaths.Add(TouchLeftMesh);
	OutPaths.Add(TouchRightMesh);
	OutPaths.Add(TouchV2LeftMesh);
	OutPaths.Add(TouchV2RightMesh);
	OutPaths.Add(TouchV3LeftMesh);
	OutPaths.Add(TouchV3RightMesh);
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXROculusTouchControllerModule, OpenXROculusTouchController)
