// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViveControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "ViveControllerKeys"

using namespace ViveControllerKeys;

class FViveControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FViveControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("Vive", LOCTEXT("ViveSubCategory", "HTC Vive"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(Vive_Left_Grip_Click, "Vive (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Menu_Click, "Vive (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trigger_Click, "Vive (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trigger_Axis, "Vive (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_X, "Vive (L) Trackpad X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Y, "Vive (L) Trackpad Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_PAIRED_KEY(Vive_Left_Trackpad_2D, "Vive (L) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "Vive", Vive_Left_Trackpad_X, Vive_Left_Trackpad_Y);
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Click, "Vive (L) Trackpad Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Touch, "Vive (L) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Up, "Vive (L) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Down, "Vive (L) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Left, "Vive (L) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Left_Trackpad_Right, "Vive (L) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Grip_Click, "Vive (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Menu_Click, "Vive (R) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trigger_Click, "Vive (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trigger_Axis, "Vive (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_X, "Vive (R) Trackpad X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Y, "Vive (R) Trackpad Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_PAIRED_KEY(Vive_Right_Trackpad_2D, "Vive (R) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "Vive", Vive_Right_Trackpad_X, Vive_Right_Trackpad_Y);
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Click, "Vive (R) Trackpad Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Touch, "Vive (R) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Up, "Vive (R) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Down, "Vive (R) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Left, "Vive (R) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
	UE_ADD_INPUT_KEY(Vive_Right_Trackpad_Right, "Vive (R) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "Vive");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FViveControllerKeysModule, ViveControllerKeys)
