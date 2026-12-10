// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OculusTouchControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "OculusTouchControllerKeys"

using namespace OculusTouchControllerKeys;

class FOculusTouchControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FOculusTouchControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("OculusTouch", LOCTEXT("OculusTouchSubCategory", "Oculus Touch"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(OculusTouch_Left_X_Click, "Oculus Touch (L) X Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Y_Click, "Oculus Touch (L) Y Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_X_Touch, "Oculus Touch (L) X Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Y_Touch, "Oculus Touch (L) Y Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Menu_Click, "Oculus Touch (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Grip_Click, "Oculus Touch (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Grip_Axis, "Oculus Touch (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Trigger_Click, "Oculus Touch (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Trigger_Axis, "Oculus Touch (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Trigger_Touch, "Oculus Touch (L) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_X, "Oculus Touch (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Y, "Oculus Touch (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_PAIRED_KEY(OculusTouch_Left_Thumbstick_2D, "Oculus Touch (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch", OculusTouch_Left_Thumbstick_X, OculusTouch_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Click, "Oculus Touch (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Touch, "Oculus Touch (L) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Up, "Oculus Touch (L) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Down, "Oculus Touch (L) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Left, "Oculus Touch (L) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Left_Thumbstick_Right, "Oculus Touch (L) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_A_Click, "Oculus Touch (R) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_B_Click, "Oculus Touch (R) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_A_Touch, "Oculus Touch (R) A Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_B_Touch, "Oculus Touch (R) B Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Grip_Click, "Oculus Touch (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Grip_Axis, "Oculus Touch (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Trigger_Click, "Oculus Touch (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Trigger_Axis, "Oculus Touch (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Trigger_Touch, "Oculus Touch (R) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_X, "Oculus Touch (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Y, "Oculus Touch (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_PAIRED_KEY(OculusTouch_Right_Thumbstick_2D, "Oculus Touch (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "OculusTouch", OculusTouch_Right_Thumbstick_X, OculusTouch_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Click, "Oculus Touch (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Touch, "Oculus Touch (R) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Up, "Oculus Touch (R) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Down, "Oculus Touch (R) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Left, "Oculus Touch (R) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
	UE_ADD_INPUT_KEY(OculusTouch_Right_Thumbstick_Right, "Oculus Touch (R) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "OculusTouch");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FOculusTouchControllerKeysModule, OculusTouchControllerKeys)
