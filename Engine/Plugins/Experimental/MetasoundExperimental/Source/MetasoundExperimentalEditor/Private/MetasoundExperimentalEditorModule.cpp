// Copyright Epic Games, Inc. All Rights Reserved.

#define LOCTEXT_NAMESPACE "MetasoundExperimentalEditor"

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

class FMetasoundExperimentalEditorModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface API
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	//~ End IModuleInterface API

private:
};

void FMetasoundExperimentalEditorModule::StartupModule()
{
}

void FMetasoundExperimentalEditorModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FMetasoundExperimentalEditorModule, MetasoundExperimentalEditor)
