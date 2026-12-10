// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ValveIndexControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "ValveIndexControllerKeys"

using namespace ValveIndexControllerKeys;

class FValveIndexControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FValveIndexControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("ValveIndex", LOCTEXT("ValveIndexSubCategory", "Valve Index"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(ValveIndex_Left_A_Click, "Valve Index (L) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_B_Click, "Valve Index (L) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_A_Touch, "Valve Index (L) A Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_B_Touch, "Valve Index (L) B Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Grip_Axis, "Valve Index (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Grip_Force, "Valve Index (L) Grip Force", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trigger_Click, "Valve Index (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trigger_Axis, "Valve Index (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trigger_Touch, "Valve Index (L) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_X, "Valve Index (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Y, "Valve Index (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_PAIRED_KEY(ValveIndex_Left_Thumbstick_2D, "Valve Index (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex", ValveIndex_Left_Thumbstick_X, ValveIndex_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Click, "Valve Index (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Touch, "Valve Index (L) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Up, "Valve Index (L) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Down, "Valve Index (L) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Left, "Valve Index (L) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Thumbstick_Right, "Valve Index (L) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_X, "Valve Index (L) Trackpad X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Y, "Valve Index (L) Trackpad Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_PAIRED_KEY(ValveIndex_Left_Trackpad_2D, "Valve Index (L) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex", ValveIndex_Left_Trackpad_X, ValveIndex_Left_Trackpad_Y);
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Force, "Valve Index (L) Trackpad Force", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Touch, "Valve Index (L) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Up, "Valve Index (L) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Down, "Valve Index (L) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Left, "Valve Index (L) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Left_Trackpad_Right, "Valve Index (L) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_A_Click, "Valve Index (R) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_B_Click, "Valve Index (R) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_A_Touch, "Valve Index (R) A Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_B_Touch, "Valve Index (R) B Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Grip_Axis, "Valve Index (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Grip_Force, "Valve Index (R) Grip Force", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trigger_Click, "Valve Index (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trigger_Axis, "Valve Index (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trigger_Touch, "Valve Index (R) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_X, "Valve Index (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Y, "Valve Index (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_PAIRED_KEY(ValveIndex_Right_Thumbstick_2D, "Valve Index (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex", ValveIndex_Right_Thumbstick_X, ValveIndex_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Click, "Valve Index (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Touch, "Valve Index (R) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Up, "Valve Index (R) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Down, "Valve Index (R) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Left, "Valve Index (R) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Thumbstick_Right, "Valve Index (R) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_X, "Valve Index (R) Trackpad X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Y, "Valve Index (R) Trackpad Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_PAIRED_KEY(ValveIndex_Right_Trackpad_2D, "Valve Index (R) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex", ValveIndex_Right_Trackpad_X, ValveIndex_Right_Trackpad_Y);
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Force, "Valve Index (R) Trackpad Force", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Touch, "Valve Index (R) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Up, "Valve Index (R) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Down, "Valve Index (R) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Left, "Valve Index (R) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
	UE_ADD_INPUT_KEY(ValveIndex_Right_Trackpad_Right, "Valve Index (R) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ValveIndex");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FValveIndexControllerKeysModule, ValveIndexControllerKeys)
