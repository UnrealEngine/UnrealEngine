// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericControllerKeys.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "GenericControllerKeys"

using namespace GenericControllerKeys;

class FGenericControllerKeysModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
};

void FGenericControllerKeysModule::StartupModule()
{
	EKeys::AddMenuCategoryDisplayInfo("GenericController", LOCTEXT("GenericControllerSubCategory", "Khronos Generic Controller"), TEXT("GraphEditor.PadEvent_16x"));

	UE_ADD_INPUT_KEY(GenericController_Left_Primary_Click, "Generic Controller (L) Primary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Left_Secondary_Click, "Generic Controller (L) Secondary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Left_Trigger_Axis, "Generic Controller (L) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Left_Grip_Axis, "Generic Controller (L) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Left_Thumbstick_X, "Generic Controller (L) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Left_Thumbstick_Y, "Generic Controller (L) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_PAIRED_KEY(GenericController_Left_Thumbstick_2D, "Generic Controller (L) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "GenericController", GenericController_Left_Thumbstick_X, GenericController_Left_Thumbstick_Y);
	UE_ADD_INPUT_KEY(GenericController_Left_Thumbstick_Click, "Generic Controller (L) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Primary_Click, "Generic Controller (R) Primary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Secondary_Click, "Generic Controller (R) Secondary Press", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Trigger_Axis, "Generic Controller (R) Trigger Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Grip_Axis, "Generic Controller (R) Grip Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Thumbstick_X, "Generic Controller (R) Thumbstick X-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_KEY(GenericController_Right_Thumbstick_Y, "Generic Controller (R) Thumbstick Y-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis1D | FKeyDetails::NotBlueprintBindableKey, "GenericController");
	UE_ADD_INPUT_PAIRED_KEY(GenericController_Right_Thumbstick_2D, "Generic Controller (R) Thumbstick 2D-Axis", FKeyDetails::GamepadKey | FKeyDetails::Axis2D | FKeyDetails::NotBlueprintBindableKey, "GenericController", GenericController_Right_Thumbstick_X, GenericController_Right_Thumbstick_Y);
	UE_ADD_INPUT_KEY(GenericController_Right_Thumbstick_Click, "Generic Controller (R) Thumbstick Button", FKeyDetails::GamepadKey | FKeyDetails::NotBlueprintBindableKey, "GenericController");
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FGenericControllerKeysModule, GenericControllerKeys)
