// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceEditorModule.h"
#include "MetaHumanLiveLinkSourceStyle.h"

#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"

#include "MetaHumanCalibrationPreProcessor.h"
#include "MetaHumanCalibrationPreProcessorCustomization.h"
#include "MetaHumanSmoothingPreProcessor.h"
#include "MetaHumanSmoothingPreProcessorCustomization.h"
#include "MetaHumanHeadTranslationPreProcessor.h"
#include "MetaHumanHeadTranslationPreProcessorCustomization.h"

void FMetaHumanLiveLinkSourceEditorModule::StartupModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	const FName& CalibrationPreProcessorClassName = UMetaHumanCalibrationPreProcessor::StaticClass()->GetFName();
	const FName& SmoothingPreProcessorClassName = UMetaHumanSmoothingPreProcessor::StaticClass()->GetFName();
	const FName& HeadTranslationPreProcessorClassName = UMetaHumanHeadTranslationPreProcessor::StaticClass()->GetFName();
	PropertyEditorModule.RegisterCustomPropertyTypeLayout(CalibrationPreProcessorClassName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMetaHumanCalibrationPreProcessorPropertyCustomization::MakeInstance));
	PropertyEditorModule.RegisterCustomPropertyTypeLayout(SmoothingPreProcessorClassName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMetaHumanSmoothingPreProcessorCustomization::MakeInstance));
	PropertyEditorModule.RegisterCustomPropertyTypeLayout(HeadTranslationPreProcessorClassName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMetaHumanHeadTranslationPreProcessorPropertyCustomization::MakeInstance));

	ClassesToUnregisterOnShutdown.Add(CalibrationPreProcessorClassName);
	ClassesToUnregisterOnShutdown.Add(SmoothingPreProcessorClassName);
	ClassesToUnregisterOnShutdown.Add(HeadTranslationPreProcessorClassName);

	FMetaHumanLiveLinkSourceStyle::Register();
}

void FMetaHumanLiveLinkSourceEditorModule::ShutdownModule()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	for (const FName& ClassToUnregisterOnShutdown : ClassesToUnregisterOnShutdown)
	{
		PropertyEditorModule.UnregisterCustomPropertyTypeLayout(ClassToUnregisterOnShutdown);
	}

	FMetaHumanLiveLinkSourceStyle::Unregister();
}

IMPLEMENT_MODULE(FMetaHumanLiveLinkSourceEditorModule, MetaHumanLiveLinkSourceEditor)
