// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViveCosmosControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "ViveCosmosControllerKeys"

using namespace ViveCosmosControllerKeys;

class FViveCosmosControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FViveCosmosControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("ViveCosmos", LOCTEXT("ViveCosmosSubCategory", "Vive Cosmos"), TEXT("GraphEditor.PadEvent_16x"));
	UE_ADD_INPUT_KEY(ViveCosmos_Left_X_Click, "Vive Cosmos (L) X Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Y_Click, "Vive Cosmos (L) Y Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Menu_Click, "Vive Cosmos (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Grip_Click, "Vive Cosmos (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Shoulder_Click, "Vive Cosmos (L) Shoulder", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Trigger_Click, "Vive Cosmos (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Trigger_Axis, "Vive Cosmos (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Thumbstick_X, "Vive Cosmos (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Thumbstick_Y, "Vive Cosmos (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_PAIRED_KEY(ViveCosmos_Left_Thumbstick_2D, "Vive Cosmos (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos", ViveCosmos_Left_Thumbstick_X, ViveCosmos_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Thumbstick_Click, "Vive Cosmos (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Left_Thumbstick_Touch, "Vive Cosmos (L) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");

	UE_ADD_INPUT_KEY(ViveCosmos_Right_A_Click, "Vive Cosmos (R) A Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_B_Click, "Vive Cosmos (R) B Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_System_Click, "Vive Cosmos (R) System", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Grip_Click, "Vive Cosmos (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Shoulder_Click, "Vive Cosmos (R) Shoulder", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Trigger_Click, "Vive Cosmos (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Trigger_Axis, "Vive Cosmos (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Thumbstick_X, "Vive Cosmos (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Thumbstick_Y, "Vive Cosmos (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_PAIRED_KEY(ViveCosmos_Right_Thumbstick_2D, "Vive Cosmos (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos", ViveCosmos_Right_Thumbstick_X, ViveCosmos_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Thumbstick_Click, "Vive Cosmos (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
	UE_ADD_INPUT_KEY(ViveCosmos_Right_Thumbstick_Touch, "Vive Cosmos (R) Thumbstick Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "ViveCosmos");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FViveCosmosControllerKeysModule, ViveCosmosControllerKeys)
