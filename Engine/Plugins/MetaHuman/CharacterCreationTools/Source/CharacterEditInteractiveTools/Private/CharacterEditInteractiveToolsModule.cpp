// Copyright Epic Games, Inc. All Rights Reserved.

// CoreUObject
#include "UObject/Class.h"
#include "UObject/UObjectBase.h"

// PropertyEditor
#include "PropertyEditorModule.h"

// Modules
#include "Modules/ModuleManager.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditToolCustomization.h"

// CharacterEditInteractiveTools
#include "Tools/CharacterMaterialEditInteractiveTool.h"

/**
 * Hosts the MetaHuman Character interactive (Interactive Tools Framework) tools shared across editors. Binds
 * the shared material-edit details customization (owned by CharacterEditToolsEditor) to this module's
 * data-driven tool property set, so any editor that loads this module gets the tool panel's UV color pickers
 * without re-registering the customization itself.
 */
class FCharacterEditInteractiveToolsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(
			UCharacterMaterialEditInteractiveToolProperties::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FCharacterMaterialEditToolCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		// StaticClass() is unsafe once the UObject system has torn down, which can happen before module
		// shutdown; skip the unregister in that case (the customization goes away with the system anyway).
		if (UObjectInitialized())
		{
			if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyModule->UnregisterCustomClassLayout(UCharacterMaterialEditInteractiveToolProperties::StaticClass()->GetFName());
			}
		}
	}
};

IMPLEMENT_MODULE(FCharacterEditInteractiveToolsModule, CharacterEditInteractiveTools);
