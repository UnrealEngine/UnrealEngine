// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CharacterCreationMessageLog.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "ICharacterEditToolsEditorModule.h"
#include "MaterialEdit/CharacterMaterialEditPropertyBagSchema.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderEditorServices.h"
#include "TattooBuilder/Customization/CharacterTattooBuilderSurfaceConfigCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditConfigCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditDirectMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditMeshSlotCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditTextureSelectionMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialEditUVMappingCustomization.h"
#include "MaterialEdit/Customization/CharacterMaterialTextureSelectionCustomization.h"
#include "MessageLogInitializationOptions.h"
#include "MessageLogModule.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Style/CharacterEditToolsEditorStyle.h"
#include "StylizedTextureSynthesisTypes.h"
#include "TextureSynthesis/CharacterTextureSynthesisInputsRows.h"
#include "TextureSynthesis/SCharacterTextureSynthesisInputs.h"
#include "TextureSynthesisConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditDirectMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditTextureSelectionMappings.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditUVMappings.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/Viewport/CharacterViewportProfileConfig.h"
#include "UObject/Class.h"
#include "UObject/UObjectBase.h"
#include "UObject/UObjectHash.h"
#include "Viewport/Customization/CharacterEditViewportProfileCustomization.h"

class FCharacterEditToolsEditorModule : public ICharacterEditToolsEditorModule
{
public:
	//~Begin ICharacterEditToolsEditorModule interface
	virtual void InitializeHierarchy(TNotNull<UCharacterMaterialEditConfig*> Config) const override
	{
		GetDefault<UCharacterMaterialEditPropertyBagSchema>()->InitializeHierarchy(Config);
	}

	virtual const ICharacterTattooBuilderEditorServices* GetTattooBuilderServices() const override
	{
		return &TattooBuilderServices;
	}
	//~End ICharacterEditToolsEditorModule interface

	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}

	virtual void StartupModule() override
	{
		SetEditorModule(this);
		FCharacterEditToolsEditorStyle::Register();
		RegisterMessageLog();
		// Tattoo Builder commands: listed (and remappable) in Editor Preferences > Keyboard Shortcuts > Tattoo Builder.
		FCharacterTattooBuilderCommands::Register();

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

		PropertyModule.RegisterCustomPropertyTypeLayout(
			FCharacterTattooBuilderSurfaceConfig::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FCharacterTattooBuilderSurfaceConfigCustomization::MakeInstance));

		// The stylized model's inputs: one material edit value of the texture synthesis mapping, drawn with its pickers.
		FCharacterTextureSynthesisInputsRowRegistry::Get().Register(FStylizedTextureSynthesisInputs::StaticStruct(), &SCharacterTextureSynthesisInputs::AddRows);

		// The other model kinds get property rows without editor code of their own; the modules of the kinds are loaded
		// once the engine is. GIsRunning is set only after the post engine init broadcast, so a module loaded in between
		// would wait for a broadcast that is over.
		if (GEngine && GEngine->IsInitialized())
		{
			RegisterModelKindRows();
		}
		else
		{
			FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FCharacterEditToolsEditorModule::RegisterModelKindRows);
		}
	}

	virtual void ShutdownModule() override
	{
		SetEditorModule(nullptr);
		FCharacterTattooBuilderCommands::Unregister();
		FCharacterEditToolsEditorStyle::Unregister();
		UnregisterMessageLog();

		// StaticStruct() is unsafe once the UObject system has torn down, which can happen before module
		// shutdown; skip the unregister in that case (the customizations go away with the system anyway).
		FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
		if (UObjectInitialized())
		{
			FCharacterTextureSynthesisInputsRowRegistry::Get().Unregister(FStylizedTextureSynthesisInputs::StaticStruct());
			for (const UScriptStruct* InputsStruct : ModelKindInputs)
			{
				FCharacterTextureSynthesisInputsRowRegistry::Get().Unregister(InputsStruct);
			}
			ModelKindInputs.Reset();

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
				PropertyModule->UnregisterCustomPropertyTypeLayout(FCharacterTattooBuilderSurfaceConfig::StaticStruct()->GetFName());
			}
		}
	}

private:
	/** The Tattoo Builder editor services (artwork library, Assembly outputs, surface data). */
	FCharacterTattooBuilderEditorServices TattooBuilderServices;

	/**
	 * Registers the default rows of the inputs struct of every model kind that the class pickers offer (a non-abstract
	 * UTextureSynthesisConfig class without HideDropdown) and has no rows registered yet.
	 */
	void RegisterModelKindRows()
	{
		TArray<UClass*> ConfigClasses;
		GetDerivedClasses(UTextureSynthesisConfig::StaticClass(), ConfigClasses);
		TArray<const UClass*> Kinds;
		for (const UClass* ConfigClass : ConfigClasses)
		{
			if (!ConfigClass->HasAnyClassFlags(CLASS_Abstract | CLASS_HideDropDown | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				Kinds.Add(ConfigClass);
			}
		}
		ModelKindInputs = FCharacterTextureSynthesisInputsRowRegistry::Get().RegisterDefaultRows(Kinds);
	}

	/** The inputs structs that RegisterModelKindRows registered. */
	TArray<const UScriptStruct*> ModelKindInputs;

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
