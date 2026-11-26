// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
/** Returns the manifests on the active manifest's parent chain, newest first. Empty when the provenance names no active manifest. */
TArray<FLineageManifestItem> BuildLineageManifests(const AssetProvenance::IProvenanceReader& InReader);
}
