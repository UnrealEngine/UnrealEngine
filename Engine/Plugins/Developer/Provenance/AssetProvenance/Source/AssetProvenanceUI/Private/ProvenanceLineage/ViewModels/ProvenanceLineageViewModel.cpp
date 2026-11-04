// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"

#include "Misc/AssertionMacros.h"
#include "ProvenanceLineage/ViewModels/LineageItemBuilder.h"

namespace UE::AssetProvenanceUI::ProvenanceLineageViewModelDetail
{
static TArray<FLineageManifestItem> BuildManifests(const TAttribute<const AssetProvenance::IProvenanceReader*>& InReader)
{
	const AssetProvenance::IProvenanceReader* const Reader = InReader.Get();
	return Reader ? BuildLineageManifests(*Reader) : TArray<FLineageManifestItem>();
}
}

namespace UE::AssetProvenanceUI
{
FProvenanceLineageViewModel::FProvenanceLineageViewModel(TAttribute<const AssetProvenance::IProvenanceReader*> InReader)
	: Reader(MoveTemp(InReader))
	, Manifests(ProvenanceLineageViewModelDetail::BuildManifests(Reader))
{
}

TConstArrayView<FLineageActionItem> FProvenanceLineageViewModel::GetActions(int32 InManifestIndex) const
{
	check(Manifests.IsValidIndex(InManifestIndex));
	return Manifests[InManifestIndex].Actions;
}
}
