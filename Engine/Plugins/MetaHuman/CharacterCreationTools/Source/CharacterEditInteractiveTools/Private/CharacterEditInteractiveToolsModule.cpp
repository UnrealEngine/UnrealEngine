// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEdit/Customization/CharacterMaterialEditToolCustomization.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Tools/CharacterMaterialEditInteractiveTool.h"
#include "Tools/CharacterMaterialOverridesInteractiveTool.h"
#include "Tools/CharacterMaterialOverridesToolCustomization.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderLayerPropertiesCustomization.h"
#include "UObject/Class.h"
#include "UObject/UObjectBase.h"

/**
 * Hosts the MetaHuman Character interactive (Interactive Tools Framework) tools shared across editors. Binds
 * the shared material-edit details customization (owned by CharacterEditToolsEditor) to this module's
 * data-driven tool property set, so any editor that loads this module gets the tool panel's UV color pickers
 * without re-registering the customization itself.
 */
class FCharacterEditInteractiveToolsModule : public IModuleInterface
{
public:
	//~Begin IModuleInterface interface
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.RegisterCustomClassLayout(
			UCharacterMaterialEditInteractiveToolProperties::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FCharacterMaterialEditToolCustomization::MakeInstance));
		PropertyModule.RegisterCustomClassLayout(
			UCharacterMaterialOverridesInteractiveToolProperties::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FCharacterMaterialOverridesToolCustomization::MakeInstance));
		PropertyModule.RegisterCustomClassLayout(
			UCharacterTattooBuilderLayerProperties::StaticClass()->GetFName(),
			FOnGetDetailCustomizationInstance::CreateStatic(&FCharacterTattooBuilderLayerPropertiesCustomization::MakeInstance));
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
				PropertyModule->UnregisterCustomClassLayout(UCharacterMaterialOverridesInteractiveToolProperties::StaticClass()->GetFName());
				PropertyModule->UnregisterCustomClassLayout(UCharacterTattooBuilderLayerProperties::StaticClass()->GetFName());
			}
		}
	}
	//~End IModuleInterface interface
};

IMPLEMENT_MODULE(FCharacterEditInteractiveToolsModule, CharacterEditInteractiveTools);
