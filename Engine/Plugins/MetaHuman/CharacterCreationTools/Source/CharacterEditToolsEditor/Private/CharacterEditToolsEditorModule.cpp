// Copyright Epic Games, Inc. All Rights Reserved.

// CoreUObject
#include "UObject/Class.h"
#include "UObject/UObjectBase.h"

// PropertyEditor
#include "PropertyEditorModule.h"

// Modules
#include "Modules/ModuleManager.h"

// CharacterEditToolsEditor
#include "Style/CharacterEditToolsEditorStyle.h"
#include "MaterialEdit/Customization/CharacterMaterialEditDirectMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditMeshSlotCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditTextureSelectionMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditUVMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialTextureSelectionCustomization.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"

class FCharacterEditToolsEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FCharacterEditToolsEditorStyle::Register();

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialMeshSlot::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditMeshSlotCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialEditDirectMapping::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditDirectMappingCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialEditUVMapping::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditUVMappingCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialEditTextureSelectionMapping::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditTextureSelectionMappingCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialTextureSelection::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialTextureSelectionCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		FCharacterEditToolsEditorStyle::Unregister();

		// StaticStruct() is unsafe once the UObject system has torn down, which can happen before module
		// shutdown; skip the unregister in that case (the customizations go away with the system anyway).
		if (UObjectInitialized())
		{
			if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialMeshSlot::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditDirectMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditUVMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditTextureSelectionMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialTextureSelection::StaticStruct()->GetFName());
			}
		}
	}
};

IMPLEMENT_MODULE(FCharacterEditToolsEditorModule, CharacterEditToolsEditor);
