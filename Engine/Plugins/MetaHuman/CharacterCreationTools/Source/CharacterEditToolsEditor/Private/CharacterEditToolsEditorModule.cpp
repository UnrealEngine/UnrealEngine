// Copyright Epic Games, Inc. All Rights Reserved.

// CoreUObject
#include "UObject/Class.h"
#include "ICharacterEditToolsEditorModule.h"
#include "UObject/UObjectBase.h"

// MessageLog
#include "MessageLogInitializationOptions.h"
#include "MessageLogModule.h"

// PropertyEditor
#include "PropertyEditorModule.h"

// Modules
#include "Modules/ModuleManager.h"

// CharacterEditToolsEditor
#include "CharacterCreationMessageLog.h"
#include "Style/CharacterEditToolsEditorStyle.h"
#include "MaterialEdit/CharacterMaterialEditPropertyBagSchema.h"
#include "MaterialEdit/Customization/CharacterMaterialEditConfigCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditDirectMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditMeshSlotCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditTextureSelectionMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditUVMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialTextureSelectionCustomization.h"
#include "Viewport/Customization/CharacterEditViewportProfileCustomization.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"
#include "Tools/Viewport/CharacterViewportProfileConfig.h"

class FCharacterEditToolsEditorModule : public ICharacterEditToolsEditorModule
{
public:
	//~Begin ICharacterEditToolsEditorModule interface
	virtual void InitializeHierarchy(TNotNull<UCharacterMaterialEditConfig*> Config) const override
	{
		GetDefault<UCharacterMaterialEditPropertyBagSchema>()->InitializeHierarchy(Config);
	}
	//~End ICharacterEditToolsEditorModule interface

	virtual void StartupModule() override
	{
		SetEditorModule(this);
		FCharacterEditToolsEditorStyle::Register();
		RegisterMessageLog();

		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomPropertyTypeLayout(
			UCharacterMaterialEditConfig::StaticClass()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialEditConfigCustomization::MakeInstance));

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
			FCharacterMaterialCustomTextureBinding::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialCustomTextureBindingCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterMaterialTextureSelection::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterMaterialTextureSelectionCustomization::MakeInstance));

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterEditViewportProfile::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterEditViewportProfileCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		SetEditorModule(nullptr);
		FCharacterEditToolsEditorStyle::Unregister();
		UnregisterMessageLog();

		// StaticStruct() is unsafe once the UObject system has torn down, which can happen before module
		// shutdown; skip the unregister in that case (the customizations go away with the system anyway).
		if (UObjectInitialized())
		{
			if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyModule->UnregisterCustomPropertyTypeLayout(UCharacterMaterialEditConfig::StaticClass()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialMeshSlot::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditDirectMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditUVMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialEditTextureSelectionMapping::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialCustomTextureBinding::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterMaterialTextureSelection::StaticStruct()->GetFName());
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterEditViewportProfile::StaticStruct()->GetFName());
			}
		}
	}

private:
	/** Registers the "Character Creation" Message Log listing shared by all Character Creation tools and hosts. */
	static void RegisterMessageLog()
	{
		FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");

		FMessageLogInitializationOptions MessageLogOptions;
		MessageLogOptions.bShowFilters = true;

		MessageLogModule.RegisterLogListing(
			UE::CharacterEditTools::CharacterCreationMessageLogName,
			NSLOCTEXT("CharacterEditToolsEditorModule", "CharacterCreationMessageLog", "Character Creation"),
			MessageLogOptions);
	}

	static void UnregisterMessageLog()
	{
		if (FMessageLogModule* MessageLogModule = FModuleManager::GetModulePtr<FMessageLogModule>("MessageLog"))
		{
			MessageLogModule->UnregisterLogListing(UE::CharacterEditTools::CharacterCreationMessageLogName);
		}
	}
};

IMPLEMENT_MODULE(FCharacterEditToolsEditorModule, CharacterEditToolsEditor);
