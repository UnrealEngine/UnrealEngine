// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Options/EImportFlags.h"

namespace UE::AssetProvenance
{
/**
 * @see IProvenanceStandard::ImportEmbedded
 * @see IProvenanceStandard::ImportSidecar
 * @see IProvenanceStandard::StartLineage
 */
struct FImportOptions
{
	/** Flags for starting provenance data from a content file. */
	EImportFlags Flags = EImportFlags::None;
};
}
