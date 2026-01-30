// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationsModule.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "WaveformTransformationLog.h"
#include "WaveformTransformationMarkersObjectCustomization.h"

DEFINE_LOG_CATEGORY(LogWaveformTransformation);

void FWaveformTransformationsModule::StartupModule()
{
	IModuleInterface::StartupModule();

	FPropertyEditorModule* PropertyEditorModule = FModuleManager::LoadModulePtr<FPropertyEditorModule>("PropertyEditor");

	if (PropertyEditorModule == nullptr)
	{
		return;
	}

	PropertyEditorModule->RegisterCustomPropertyTypeLayout(
		"WaveformTransformationMarkers",
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FWaveformTransformationMarkersObjectCustomization::MakeInstance)
	);

	PropertyEditorModule->NotifyCustomizationModuleChanged();
}

void FWaveformTransformationsModule::ShutdownModule()
{
	IModuleInterface::ShutdownModule();

	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

		PropertyEditorModule.UnregisterCustomPropertyTypeLayout("WaveformTransformationMarkers");
		PropertyEditorModule.NotifyCustomizationModuleChanged();
	}
}

IMPLEMENT_MODULE(FWaveformTransformationsModule, WaveformTransformations);