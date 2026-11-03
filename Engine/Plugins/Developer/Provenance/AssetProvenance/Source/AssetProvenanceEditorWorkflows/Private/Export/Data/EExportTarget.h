// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenanceEditorWorkflows
{
/** Where an exported file's provenance is written. */
enum class EExportTarget : uint8
{
	Embed,
	Sidecar,
	EmbedAndSidecar,

	Count
};
}
