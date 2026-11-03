// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "Settings/ExportSettings.h"
#include "Settings/ImportSettings.h"

#include "ProvenanceEditorWorkflowSettings.generated.h"

/**
 * How editor workflows record provenance.
 *
 * Project rather than per-user settings, because they decide what an asset carries: everyone importing the same file
 * must end up with the same asset.
 */
UCLASS(config = Editor, defaultconfig, meta = (DisplayName = "Provenance Editor Workflows"))
class ASSETPROVENANCEEDITORWORKFLOWS_API UProvenanceEditorWorkflowSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, config, Category = "General", meta = (ShowOnlyInnerProperties))
	FAssetProvenanceEditorWorkflows_ImportSettings Import;

	UPROPERTY(EditAnywhere, config, Category = "General", meta = (ShowOnlyInnerProperties))
	FAssetProvenanceEditorWorkflows_ExportSettings Export;
};
