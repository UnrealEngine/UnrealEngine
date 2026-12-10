// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRGenericControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OpenXRGenericControllerKeys"

using namespace OpenXRGenericControllerKeys;

class FOpenXRGenericControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FOpenXRGenericControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("OpenXRGenericController", LOCTEXT("OpenXRGenericControllerSubCategory", "OpenXR Generic Controller"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Primary_Click, "OpenXR Generic Controller (L) Primary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Secondary_Click, "OpenXR Generic Controller (L) Secondary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Trigger_Axis, "OpenXR Generic Controller (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Grip_Axis, "OpenXR Generic Controller (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Thumbstick_X, "OpenXR Generic Controller (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Thumbstick_Y, "OpenXR Generic Controller (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_PAIRED_KEY(OpenXRGenericController_Left_Thumbstick_2D, "OpenXR Generic Controller (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController", OpenXRGenericController_Left_Thumbstick_X, OpenXRGenericController_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(OpenXRGenericController_Left_Thumbstick_Click, "OpenXR Generic Controller (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Primary_Click, "OpenXR Generic Controller (R) Primary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Secondary_Click, "OpenXR Generic Controller (R) Secondary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Trigger_Axis, "OpenXR Generic Controller (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Grip_Axis, "OpenXR Generic Controller (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Thumbstick_X, "OpenXR Generic Controller (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Thumbstick_Y, "OpenXR Generic Controller (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
	UE_ADD_INPUT_PAIRED_KEY(OpenXRGenericController_Right_Thumbstick_2D, "OpenXR Generic Controller (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController", OpenXRGenericController_Right_Thumbstick_X, OpenXRGenericController_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(OpenXRGenericController_Right_Thumbstick_Click, "OpenXR Generic Controller (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OpenXRGenericController");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOpenXRGenericControllerKeysModule, OpenXRGenericControllerKeys)
