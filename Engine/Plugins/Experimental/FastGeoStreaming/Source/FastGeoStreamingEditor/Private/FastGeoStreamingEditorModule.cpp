// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoStreamingEditorModule.h"
#include "FastGeoDetailsCustomization.h"
#include "FastGeoWorldPartitionRuntimeCellTransformer.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FFastGeoStreamingEditorModule, FastGeoStreamingEditor);

void FFastGeoStreamingEditorModule::StartupModule()
{
	// Register property grid customization
	if (FPropertyEditorModule* const PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
	{
		PropertyModule->RegisterCustomPropertyTypeLayout(FFastGeoConversionButton::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FConvertFastGeoSettingsAssetButtonCustomization::MakeInstance));
	}
}

void FFastGeoStreamingEditorModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded(TEXT("PropertyEditor")))
	{
		if (FPropertyEditorModule* const PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyModule->UnregisterCustomPropertyTypeLayout(FFastGeoConversionButton::StaticStruct()->GetFName());
		}
	}
}