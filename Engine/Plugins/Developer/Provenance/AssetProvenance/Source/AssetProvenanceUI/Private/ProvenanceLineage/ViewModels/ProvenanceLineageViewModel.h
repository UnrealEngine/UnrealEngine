// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Misc/Attribute.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance { class IProvenanceReader; }

namespace UE::AssetProvenanceUI
{
/** What the provenance lineage widget displays. */
class FProvenanceLineageViewModel : public FNoncopyable
{
public:

	/** Reads InReader once. A null reader yields no manifests. */
	explicit FProvenanceLineageViewModel(TAttribute<const AssetProvenance::IProvenanceReader*> InReader);

	/** Returns the manifests on the parent chain, newest first. Empty when there is no provenance. */
	TConstArrayView<FLineageManifestItem> GetManifests() const { return Manifests; }

	/** Returns the actions of the manifest at InManifestIndex in GetManifests, newest first. */
	TConstArrayView<FLineageActionItem> GetActions(int32 InManifestIndex) const;

private:

	const TAttribute<const AssetProvenance::IProvenanceReader*> Reader;

	/** Declared after Reader, which it is built from. */
	const TArray<FLineageManifestItem> Manifests;
};
}
