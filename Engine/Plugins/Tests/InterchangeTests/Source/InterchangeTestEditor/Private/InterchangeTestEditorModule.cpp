// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeTestEditorModule.h"
#include "InterchangeTestFunctionLayout.h"
#include "InterchangeTestPlanPipelineSettingsLayout.h"
#include "InterchangeTestFunction.h"
#include "InterchangeTestPlanPipelineSettings.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"


#define LOCTEXT_NAMESPACE "InterchangeTestEditorModule"


FInterchangeTestEditorModule& FInterchangeTestEditorModule::Get()
{
	return FModuleManager::LoadModuleChecked<FInterchangeTestEditorModule>(INTERCHANGETESTEDITOR_MODULE_NAME);
}


bool FInterchangeTestEditorModule::IsAvailable()
{
	return FModuleManager::Get().IsModuleLoaded(INTERCHANGETESTEDITOR_MODULE_NAME);
}


void FInterchangeTestEditorModule::StartupModule()
{
	// Register the FInterchangeTestFunction struct customization
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FInterchangeTestFunction::StaticStruct()->GetFName(),
	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FInterchangeTestFunctionLayout::MakeInstance));

	PropertyModule.RegisterCustomPropertyTypeLayout(FInterchangeTestPlanPipelineSettings::StaticStruct()->GetFName(),
	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FInterchangeTestPlanPipelineSettingsLayout::MakeInstance));

	PropertyModule.RegisterCustomPropertyTypeLayout(FInterchangeImportIntoLevelBoolean::StaticStruct()->GetFName(),
	FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FInterchangeTestPlanImportIntoLevelLayout::MakeInstance));

	PropertyModule.NotifyCustomizationModuleChanged();
}


void FInterchangeTestEditorModule::ShutdownModule()
{
	if (UObjectInitialized())
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInterchangeTestFunction::StaticStruct()->GetFName());
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInterchangeTestPlanPipelineSettings::StaticStruct()->GetFName());
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInterchangeImportIntoLevelBoolean::StaticStruct()->GetFName());
	}
}


IMPLEMENT_MODULE(FInterchangeTestEditorModule, InterchangeTestEditor);


#undef LOCTEXT_NAMESPACE

