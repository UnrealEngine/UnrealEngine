// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MixedRealityControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "MixedRealityControllerKeys"

using namespace MixedRealityControllerKeys;

class FMixedRealityControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FMixedRealityControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("MixedReality", LOCTEXT("MixedRealitySubCategory", "Windows Mixed Reality"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(MixedReality_Left_Menu_Click, "Mixed Reality (L) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Grip_Click, "Mixed Reality (L) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trigger_Click, "Mixed Reality (L) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trigger_Axis, "Mixed Reality (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_X, "Mixed Reality (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Y, "Mixed Reality (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_PAIRED_KEY(MixedReality_Left_Thumbstick_2D, "Mixed Reality (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "MixedReality", MixedReality_Left_Thumbstick_X, MixedReality_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Click, "Mixed Reality (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Up, "Mixed Reality (L) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Down, "Mixed Reality (L) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Left, "Mixed Reality (L) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Thumbstick_Right, "Mixed Reality (L) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_X, "Mixed Reality (L) Trackpad X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Y, "Mixed Reality (L) Trackpad Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_PAIRED_KEY(MixedReality_Left_Trackpad_2D, "Mixed Reality (L) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "MixedReality", MixedReality_Left_Trackpad_X, MixedReality_Left_Trackpad_Y);
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Click, "Mixed Reality (L) Trackpad Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Touch, "Mixed Reality (L) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Up, "Mixed Reality (L) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Down, "Mixed Reality (L) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Left, "Mixed Reality (L) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Left_Trackpad_Right, "Mixed Reality (L) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Menu_Click, "Mixed Reality (R) Menu", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Grip_Click, "Mixed Reality (R) Grip", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trigger_Click, "Mixed Reality (R) Trigger", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trigger_Axis, "Mixed Reality (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_X, "Mixed Reality (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Y, "Mixed Reality (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_PAIRED_KEY(MixedReality_Right_Thumbstick_2D, "Mixed Reality (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "MixedReality", MixedReality_Right_Thumbstick_X, MixedReality_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Click, "Mixed Reality (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Up, "Mixed Reality (R) Thumbstick Up", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Down, "Mixed Reality (R) Thumbstick Down", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Left, "Mixed Reality (R) Thumbstick Left", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Thumbstick_Right, "Mixed Reality (R) Thumbstick Right", FKeyDetails::GamepadKey | FKeyDetails::ButtonAxis | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_X, "Mixed Reality (R) Trackpad X", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Y, "Mixed Reality (R) Trackpad Y", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_PAIRED_KEY(MixedReality_Right_Trackpad_2D, "Mixed Reality (R) Trackpad 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "MixedReality", MixedReality_Right_Trackpad_X, MixedReality_Right_Trackpad_Y);
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Click, "Mixed Reality (R) Trackpad Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Touch, "Mixed Reality (R) Trackpad Touch", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Up, "Mixed Reality (R) Trackpad Up", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Down, "Mixed Reality (R) Trackpad Down", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Left, "Mixed Reality (R) Trackpad Left", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
	UE_ADD_INPUT_KEY(MixedReality_Right_Trackpad_Right, "Mixed Reality (R) Trackpad Right", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "MixedReality");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FMixedRealityControllerKeysModule, MixedRealityControllerKeys)
