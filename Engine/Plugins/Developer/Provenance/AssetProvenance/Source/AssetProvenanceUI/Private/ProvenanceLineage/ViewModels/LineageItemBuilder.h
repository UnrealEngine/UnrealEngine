// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
/**
 * Returns InRootManifestIndex and the manifests on its parent chain, newest first. Empty when InRootManifestIndex names no manifest.
 * Leaves out an empty working manifest. @see IProvenanceReader::IsEmptyWorkingManifest
 */
TArray<FLineageManifestItem> BuildLineageManifests(const AssetProvenance::IProvenanceReader& InReader, int32 InRootManifestIndex);

/** Returns what to call the manifest at InManifestIndex: its title, else "This asset". InReader may be null. */
FText MakeManifestCrumbTitle(const AssetProvenance::IProvenanceReader* InReader, int32 InManifestIndex);
}
