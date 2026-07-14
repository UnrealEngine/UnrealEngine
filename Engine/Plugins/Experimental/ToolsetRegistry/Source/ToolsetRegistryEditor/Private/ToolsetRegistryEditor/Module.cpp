// Copyright Epic Games, Inc. All Rights Reserved.


#include "ToolsetRegistryEditor/Module.h"

#include "Modules/ModuleManager.h"

#include "ToolsetRegistry/PluginManifestBaker.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FToolsetRegistryEditorModule"


/*virtual*/ void FToolsetRegistryEditorModule::StartupModule()
{
	// Install the editor-side implementation of UToolsetRegistry::FinalizeToolsetsForPlugin.
	// Runtime module holds the slot; cooked builds never load this module so the slot
	// stays empty there and FinalizeToolsetsForPlugin is a silent no-op.
	UE::ToolsetRegistry::SetFinalizeToolsetsForPluginCallback(
		[](FName PluginName)
		{
			UE::ToolsetRegistry::SaveManifestForPlugin(PluginName);
		});
}


/*virtual*/ void FToolsetRegistryEditorModule::ShutdownModule()
{
	UE::ToolsetRegistry::SetFinalizeToolsetsForPluginCallback({});
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FToolsetRegistryEditorModule, ToolsetRegistryEditor);
DEFINE_LOG_CATEGORY(LogToolsetRegistryEditor);
