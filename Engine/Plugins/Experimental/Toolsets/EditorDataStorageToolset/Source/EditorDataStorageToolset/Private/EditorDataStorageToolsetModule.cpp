// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDataStorageToolsetModule.h"
#include "EditorDataStorageToolset.h"
#include "EditorDataStorageUIToolset.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

IMPLEMENT_MODULE(FEditorDataStorageToolsetModule, EditorDataStorageToolset)

void FEditorDataStorageToolsetModule::StartupModule()
{
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddLambda([]()
	{
		UToolsetRegistry::RegisterToolsetClass(UEditorDataStorageToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UEditorDataStorageUIToolset::StaticClass());
	});
}

void FEditorDataStorageToolsetModule::ShutdownModule()
{
	UToolsetRegistry::UnregisterToolsetClass(UEditorDataStorageUIToolset::StaticClass());
	UToolsetRegistry::UnregisterToolsetClass(UEditorDataStorageToolset::StaticClass());
}
