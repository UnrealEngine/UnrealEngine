// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetProvenanceEditorWorkflowsModule.h"

#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

namespace UE::AssetProvenanceEditorWorkflows
{
void FAssetProvenanceEditorWorkflowsModule::StartupModule()
{
	if (GEngine && GEngine->IsInitialized())
	{
		OnPostEngineInit();
		return;
	}

	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FAssetProvenanceEditorWorkflowsModule::OnPostEngineInit);
}

void FAssetProvenanceEditorWorkflowsModule::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
	ExportProvenanceFeature.Reset();
	ImportProvenanceWorkflow.Reset();
}

void FAssetProvenanceEditorWorkflowsModule::OnPostEngineInit()
{
	ImportProvenanceWorkflow = MakeUnique<FImportProvenanceWorkflow>();
	ExportProvenanceFeature = MakeUnique<FExportProvenanceFeature>();
}

IMPLEMENT_MODULE(FAssetProvenanceEditorWorkflowsModule, AssetProvenanceEditorWorkflows)
}
