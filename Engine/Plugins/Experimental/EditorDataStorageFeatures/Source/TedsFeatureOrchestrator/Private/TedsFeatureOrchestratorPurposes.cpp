// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestratorPurposes.h"

#define LOCTEXT_NAMESPACE "TedsFeatureOrchestrator"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

const IUiProvider::FPurposeID FPurposes::OrchestratorPaneID(FPurposes::OrchestratorPanePurposeInfo().GeneratePurposeID());

IUiProvider::FPurposeInfo FPurposes::OrchestratorPanePurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"FeatureOrchestrator", "Pane", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("FeatureOrchestratorPane_PurposeDescription", "Presents the active panels of the feature.")
	);
}

const IUiProvider::FPurposeID FPurposes::SpacePickerID(FPurposes::SpacePickerPurposeInfo().GeneratePurposeID());

IUiProvider::FPurposeInfo FPurposes::SpacePickerPurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"FeatureOrchestrator", "SpacePicker", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("FeatureOrchestratorSpacePicker_PurposeDescription", "Shows and picks the Feature Space of the orchestrator panes hosted under a scope.")
	);
}

const IUiProvider::FPurposeID FPurposes::ToolbarID(FPurposes::ToolbarPurposeInfo().GeneratePurposeID());

IUiProvider::FPurposeInfo FPurposes::ToolbarPurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"FeatureOrchestrator", "Toolbar", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("FeatureOrchestratorToolbar_PurposeDescription", "Shows what the features of the orchestrator pane shown under a scope contribute to one toolbar location.")
	);
}

}

#undef LOCTEXT_NAMESPACE
