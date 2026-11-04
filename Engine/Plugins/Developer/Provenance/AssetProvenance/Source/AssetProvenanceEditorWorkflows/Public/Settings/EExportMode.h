// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "EExportMode.generated.h"

/** How an exported file carries the provenance of the asset it was exported from. */
UENUM()
enum class EAssetProvenanceEditorWorkflows_ExportMode : uint8
{
	/** Exports no provenance. */
	Disabled,

	/** Embeds the provenance into the exported file. Formats that cannot carry it get a sidecar file instead. */
	Embed,

	/**
	 * Writes the provenance to a sidecar file next to the exported file.
	 *
	 * A file that still carries the provenance it was imported with also gets the new provenance embedded, because readers
	 * ignore a sidecar when the file embeds provenance of its own.
	 */
	Sidecar,

	Count UMETA(Hidden)
};

namespace UE::AssetProvenanceEditorWorkflows
{
using EExportMode = EAssetProvenanceEditorWorkflows_ExportMode;
}
