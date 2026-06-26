// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryEditor/Module.h"

#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryEditorModule"


/*virtual*/ void FToolsetRegistryEditorModule::StartupModule()
{
}


/*virtual*/ void FToolsetRegistryEditorModule::ShutdownModule()
{
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryEditorModule, ToolsetRegistryEditor);
DEFINE_LOG_CATEGORY(LogToolsetRegistryEditor);
