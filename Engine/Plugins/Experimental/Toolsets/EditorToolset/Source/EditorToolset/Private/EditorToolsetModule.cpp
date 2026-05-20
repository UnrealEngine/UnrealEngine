// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "EditorAppToolset.h"
#include "LogsToolset.h"
#include "SourceControlToolset.h"

#define LOCTEXT_NAMESPACE "FEditorToolsetModule"

class FEditorToolsetModule : public IModuleInterface
{
	void StartupModule()
	{
		UToolsetRegistry::RegisterToolsetClass(UEditorAppToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(USourceControlToolset::StaticClass());
	}

	void ShutdownModule()
	{
		UToolsetRegistry::UnregisterToolsetClass(USourceControlToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UEditorAppToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEditorToolsetModule, EditorToolset)
