// Copyright Epic Games, Inc. All Rights Reserved.

#include "Export/ExportProvenanceFeature.h"

#include "IAssetProvenanceModule.h"
#include "Settings/ProvenanceEditorWorkflowSettings.h"
#include "Settings/ProvenanceEditorWorkflowUserSettings.h"

namespace UE::AssetProvenanceEditorWorkflows
{
FExportProvenanceFeature::FExportProvenanceFeature()
	: ViewModel(
		MakeShared<FExportProvenanceViewModel>(
			AssetProvenance::IAssetProvenanceModule::Get(),
			AssetProvenance::IAssetProvenanceModule::Get().GetProvenanceAccess(),
			GetDefault<UProvenanceEditorWorkflowSettings>()->Export,
			*GetMutableDefault<UProvenanceEditorWorkflowUserSettings>()
		)
	)
	, NotificationView(ViewModel)
	, SidecarConflictView(ViewModel)
{
	Listener.OnAssetExportStarting().AddSP(ViewModel, &FExportProvenanceViewModel::HandleAssetExportStarting);
	Listener.OnAssetExportEnded().AddSP(ViewModel, &FExportProvenanceViewModel::HandleAssetExportEnded);
}
}
