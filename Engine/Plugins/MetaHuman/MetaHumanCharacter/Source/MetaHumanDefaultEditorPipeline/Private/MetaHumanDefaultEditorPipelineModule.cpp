// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanDefaultEditorPipelineLog.h"
#include "MetaHumanDefaultEditorPipelineBase.h"

#include "Customizations/MetaHumanMaterialBakingOptionsDetailCustomization.h"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

class FMetaHumanDefaultEditorPipelineModule : public IModuleInterface
{
public:

	virtual void StartupModule() override
	{
		MetaHumanMaterialBakingOptionsName = FMetaHumanMaterialBakingOptions::StaticStruct()->GetFName();
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

		PropertyModule.RegisterCustomPropertyTypeLayout(MetaHumanMaterialBakingOptionsName,
														FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FMetaHumanMaterialBakingOptionsDetailCustomziation::MakeInstance));
	}

	virtual void ShutdownModule() override
	{
		if (FPropertyEditorModule* PropertyModulePtr = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			PropertyModulePtr->UnregisterCustomPropertyTypeLayout(MetaHumanMaterialBakingOptionsName);
		}
	}

private:
	FName MetaHumanMaterialBakingOptionsName;
};

IMPLEMENT_MODULE(FMetaHumanDefaultEditorPipelineModule, MetaHumanDefaultEditorPipeline);

DEFINE_LOG_CATEGORY(LogMetaHumanDefaultEditorPipeline);
