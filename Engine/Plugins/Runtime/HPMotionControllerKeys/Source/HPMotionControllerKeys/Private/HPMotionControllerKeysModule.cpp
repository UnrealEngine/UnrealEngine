// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HPMotionControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "HPMotionControllerKeys"

using namespace HPMotionControllerKeys;

class FHPMotionControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FHPMotionControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("HPMixedRealityController", LOCTEXT("HPMixedRealityControllerSubCategory", "HP Mixed Reality Controller"), TEXT("GraphEditor.PadEvent_16x"));

	// Left
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_X_Click, "HP Mixed Reality (L) X Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Y_Click, "HP Mixed Reality (L) Y Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Menu_Click, "HP Mixed Reality (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Grip_Click, "HP Mixed Reality (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Grip_Axis, "HP Mixed Reality (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Trigger_Click, "HP Mixed Reality (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Trigger_Axis, "HP Mixed Reality (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Thumbstick_X, "HP Mixed Reality (L) Thumbstick X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Thumbstick_Y, "HP Mixed Reality (L) Thumbstick Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Left_Thumbstick_Click, "HP Mixed Reality (L) Thumbstick", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");

	// Right
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_A_Click, "HP Mixed Reality (R) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_B_Click, "HP Mixed Reality (R) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Menu_Click, "HP Mixed Reality (R) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Grip_Click, "HP Mixed Reality (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Grip_Axis, "HP Mixed Reality (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Trigger_Click, "HP Mixed Reality (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Trigger_Axis, "HP Mixed Reality (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Thumbstick_X, "HP Mixed Reality (R) Thumbstick X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Thumbstick_Y, "HP Mixed Reality (R) Thumbstick Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
	UE_ADD_INPUT_KEY(HPMixedRealityController_Right_Thumbstick_Click, "HP Mixed Reality (R) Thumbstick", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "HPMixedRealityController");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FHPMotionControllerKeysModule, HPMotionControllerKeys)
