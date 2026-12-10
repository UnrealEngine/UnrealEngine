// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

struct FPurposes
{
	UE_API static const IUiProvider::FPurposeID OrchestratorPaneID;

	UE_API static IUiProvider::FPurposeInfo OrchestratorPanePurposeInfo();

	/**
	 * A picker for the Feature Spaces of the orchestrator panes hosted under a scope. It shows the FFeatureSpaceModel of
	 * the FFeatureOrchestratorHostScope found from the target row, or else from the current scope.
	 */
	UE_API static const IUiProvider::FPurposeID SpacePickerID;

	UE_API static IUiProvider::FPurposeInfo SpacePickerPurposeInfo();

	/**
	 * The primary toolbar of the orchestrator panes hosted under a scope.
	 */
	UE_API static const IUiProvider::FPurposeID ToolbarID;

	UE_API static IUiProvider::FPurposeInfo ToolbarPurposeInfo();
};

/** The arguments a toolbar built through FPurposes::ToolbarID reads. */
struct FToolbarMetadataKeys
{
	/** Required: the ToolMenus menu the toolbar generates, as FMenuContribution::Location names it. */
	static const inline FName Location = "Location";

	/** The name of an FToolBarStyle in the app style, for a menu nobody registered, which the toolbar then registers. */
	static const inline FName Style = "Style";
};

}

#undef UE_API

