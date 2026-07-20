// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolEditor.h"
#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolEditorToolLibrary.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolLibrary.h"

#include "Editor.h"
#include "KismetCompilerModule.h"
#include "Misc/CoreDelegates.h"

#define LOCTEXT_NAMESPACE "FModelContextProtocolEditorModule"

void FModelContextProtocolEditorModule::StartupModule()
{
	IKismetCompilerInterface& KismetCompilerModule = FModuleManager::LoadModuleChecked<IKismetCompilerInterface>(KISMET_COMPILER_MODULENAME);
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolToolLibrary::StaticClass(), UModelContextProtocolToolLibraryBlueprint::StaticClass());
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolEditorToolLibrary::StaticClass(), UModelContextProtocolEditorToolLibraryBlueprint::StaticClass());

	if (GEditor)
	{
		StartServerIfAutoStartEnabled();
	}
	else
	{
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddLambda([this]()
		{
			StartServerIfAutoStartEnabled();
		});
	}
}

void FModelContextProtocolEditorModule::StartServerIfAutoStartEnabled()
{
	if (!UE::ModelContextProtocol::ShouldAutoStartServer())
	{
		return;
	}
	if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
	{
		Module->StartServer(UE::ModelContextProtocol::GetServerPortNumber(), UE::ModelContextProtocol::GetServerUrlPath());
	}
}

void FModelContextProtocolEditorModule::ShutdownModule()
{
	if (PostEngineInitHandle.IsValid())
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		PostEngineInitHandle.Reset();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FModelContextProtocolEditorModule, ModelContextProtocolEditor)
