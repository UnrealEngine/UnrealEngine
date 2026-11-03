// Copyright Epic Games, Inc. All Rights Reserved.

#include "Import/ImportProvenanceWorkflow.h"

#include "IAssetProvenanceModule.h"
#include "Settings/ProvenanceEditorWorkflowSettings.h"

namespace UE::AssetProvenanceEditorWorkflows
{
FImportProvenanceWorkflow::FImportProvenanceWorkflow()
	: Updater(
		AssetProvenance::IAssetProvenanceModule::Get(),
		AssetProvenance::IAssetProvenanceModule::Get().GetProvenanceAccess(),
		GetDefault<UProvenanceEditorWorkflowSettings>()->Import
		)
	, Listener(Updater)
{
}
}
