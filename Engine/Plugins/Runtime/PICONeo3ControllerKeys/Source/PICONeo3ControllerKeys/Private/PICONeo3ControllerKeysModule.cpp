// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PICONeo3ControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "PICONeo3ControllerKeys"

using namespace PICONeo3ControllerKeys;

class FPICONeo3ControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FPICONeo3ControllerKeysModule::StartupModule()
{
	// Register PICO Neo3 Controller
	EKeys::AddMenuCategoryDisplayInfo("PICONeo3", LOCTEXT("PICONeo3SubCategory", "PICO Neo3 Controller"), TEXT("GraphEditor.PadEvent_16x"));

	// PICO Neo3 Left Controller Keys
	UE_ADD_INPUT_KEY(PICONeo3_Left_X_Click, "PICO Neo3 (L) X Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Y_Click, "PICO Neo3 (L) Y Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_X_Touch, "PICO Neo3 (L) X Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Y_Touch, "PICO Neo3 (L) Y Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Menu_Click, "PICO Neo3 (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Grip_Click, "PICO Neo3 (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Grip_Axis, "PICO Neo3 (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Trigger_Click, "PICO Neo3 (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Trigger_Axis, "PICO Neo3 (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Trigger_Touch, "PICO Neo3 (L) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Thumbstick_X, "PICO Neo3 (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Thumbstick_Y, "PICO Neo3 (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_PAIRED_KEY(PICONeo3_Left_Thumbstick_2D, "PICO Neo3 (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3", PICONeo3_Left_Thumbstick_X, PICONeo3_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(PICONeo3_Left_Thumbstick_Click, "PICO Neo3 (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Left_Thumbstick_Touch, "PICO Neo3 (L) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");

	// PICO Neo3 Right Controller Keys
	UE_ADD_INPUT_KEY(PICONeo3_Right_A_Click, "PICO Neo3 (R) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_B_Click, "PICO Neo3 (R) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_A_Touch, "PICO Neo3 (R) A Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_B_Touch, "PICO Neo3 (R) B Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Grip_Click, "PICO Neo3 (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Grip_Axis, "PICO Neo3 (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Trigger_Click, "PICO Neo3 (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Trigger_Axis, "PICO Neo3 (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Trigger_Touch, "PICO Neo3 (R) Trigger Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Thumbstick_X, "PICO Neo3 (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Thumbstick_Y, "PICO Neo3 (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_PAIRED_KEY(PICONeo3_Right_Thumbstick_2D, "PICO Neo3 (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "PICONeo3", PICONeo3_Right_Thumbstick_X, PICONeo3_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(PICONeo3_Right_Thumbstick_Click, "PICO Neo3 (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
	UE_ADD_INPUT_KEY(PICONeo3_Right_Thumbstick_Touch, "PICO Neo3 (R) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "PICONeo3");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPICONeo3ControllerKeysModule, PICONeo3ControllerKeys)
