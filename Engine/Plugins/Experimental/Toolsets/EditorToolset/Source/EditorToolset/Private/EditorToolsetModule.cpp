// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "EditorAppToolset.h"
#include "LogsToolset.h"
#include "SourceControlToolset.h"
#include "UndoHistoryToolset.h"
#include "UserDefinedEnumToolset.h"
#include "UserDefinedStructToolset.h"

#define LOCTEXT_NAMESPACE "FEditorToolsetModule"

class FEditorToolsetModule : public IModuleInterface
{
	void StartupModule()
	{
		UToolsetRegistry::RegisterToolsetClass(UEditorAppToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(USourceControlToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UUndoHistoryToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UUserDefinedEnumToolset::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UUserDefinedStructToolset::StaticClass());
	}

	void ShutdownModule()
	{
		UToolsetRegistry::UnregisterToolsetClass(UUserDefinedStructToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UUserDefinedEnumToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UUndoHistoryToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(USourceControlToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(ULogsToolset::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UEditorAppToolset::StaticClass());
	}
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEditorToolsetModule, EditorToolset)
