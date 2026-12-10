// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeToolLog.h"

#include "MaterialBakeChannelMappingCustomization.h"
#include "MaterialBakeAsset.h"

#include "CoreGlobals.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogMaterialBakeTool);

class FMaterialBakeToolModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		ChannelMappingPropertyTypeName = FMaterialBakeChannelMapping::StaticStruct()->GetFName();
		PropertyEditor.RegisterCustomPropertyTypeLayout(
			ChannelMappingPropertyTypeName,
			FOnGetPropertyTypeCustomizationInstance::CreateStatic(&UE::MaterialBakeTool::Private::FChannelMappingCustomization::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
			{
				PropertyEditor->UnregisterCustomPropertyTypeLayout(ChannelMappingPropertyTypeName);
			}
		}
	}

private:
	FName ChannelMappingPropertyTypeName;
};

IMPLEMENT_MODULE(FMaterialBakeToolModule, MaterialBakeTool);
