// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolEditor.h"
#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolEditorToolLibrary.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolLibrary.h"

#include "Editor.h"
#include "KismetCompilerModule.h"
#include "Misc/CoreDelegates.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#define LOCTEXT_NAMESPACE "FModelContextProtocolEditorModule"

void FModelContextProtocolEditorModule::StartupModule()
{
	IKismetCompilerInterface& KismetCompilerModule = FModuleManager::LoadModuleChecked<IKismetCompilerInterface>("KismetCompiler");
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolToolLibrary::StaticClass(), UModelContextProtocolToolLibraryBlueprint::StaticClass());
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolEditorToolLibrary::StaticClass(), UModelContextProtocolEditorToolLibraryBlueprint::StaticClass());

	// Re-register adapters when MCP tools are refreshed
	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		OnRefreshToolsHandle = Module->OnRefreshTools().AddLambda([this]()
		{
			ToolsetRegistryAdapterManager.RegisterTools();
		});
	}

	// Defer ToolsetRegistry binding and auto-start until the editor is fully initialized
	// (GEditor and editor subsystems are not available during StartupModule)
	PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda([this]()
	{
		// Subscribe to ToolsetRegistry changes so adapters are re-registered when toolsets are added
		if (UToolsetRegistrySubsystem* ToolsetRegistrySubsystem = GEditor ? GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr)
		{
			OnToolsetRegisteredHandle = ToolsetRegistrySubsystem->ToolsetRegistry.OnToolsetRegistered().AddLambda([this]()
			{
				ToolsetRegistryAdapterManager.RegisterTools();
			});
		}

		// Initial registration of any toolsets already loaded
		ToolsetRegistryAdapterManager.RegisterTools();

		// Auto-start the MCP server if configured
		if (UE::ModelContextProtocol::ShouldAutoStartServer())
		{
			if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
			{
				Module->StartServer(UE::ModelContextProtocol::GetServerPortNumber(), UE::ModelContextProtocol::GetServerUrlPath());
			}
		}
	});
}

void FModelContextProtocolEditorModule::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);

	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		Module->OnRefreshTools().Remove(OnRefreshToolsHandle);
	}

	if (UToolsetRegistrySubsystem* ToolsetRegistrySubsystem = GEditor ? GEditor->GetEditorSubsystem<UToolsetRegistrySubsystem>() : nullptr)
	{
		ToolsetRegistrySubsystem->ToolsetRegistry.OnToolsetRegistered().Remove(OnToolsetRegisteredHandle);
	}

	ToolsetRegistryAdapterManager.DeregisterTools();
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FModelContextProtocolEditorModule, ModelContextProtocolEditor)
