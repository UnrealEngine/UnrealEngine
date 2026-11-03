// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Settings/EExportMode.h"
#include "UObject/ObjectMacros.h"

#include "ExportSettings.generated.h"

/** How exporting an asset treats the asset's provenance. */
USTRUCT()
struct ASSETPROVENANCEEDITORWORKFLOWS_API FAssetProvenanceEditorWorkflows_ExportSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = "Export")
	EAssetProvenanceEditorWorkflows_ExportMode Mode = EAssetProvenanceEditorWorkflows_ExportMode::Embed;
};

namespace UE::AssetProvenanceEditorWorkflows
{
using FExportSettings = FAssetProvenanceEditorWorkflows_ExportSettings;
}
