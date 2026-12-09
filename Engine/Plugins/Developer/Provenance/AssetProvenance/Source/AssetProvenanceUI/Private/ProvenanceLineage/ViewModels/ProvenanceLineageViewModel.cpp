// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/ProvenanceLineageViewModel.h"

#include "Provenance/Data/Generic/ManifestThumbnail.h"
#include "Provenance/Interface/Read/IProvenanceReader.h"
#include "ProvenanceLineage/ViewModels/LineageItemBuilder.h"

namespace UE::AssetProvenanceUI
{
FProvenanceLineageViewModel::FProvenanceLineageViewModel(TAttribute<const AssetProvenance::IProvenanceReader*> InReader)
	: Reader(MoveTemp(InReader))
{
}

TArray<FLineageManifestItem> FProvenanceLineageViewModel::BuildLineage(int32 InRootManifestIndex) const
{
	const AssetProvenance::IProvenanceReader* const CurrentReader = Reader.Get();
	return CurrentReader ? BuildLineageManifests(*CurrentReader, InRootManifestIndex) : TArray<FLineageManifestItem>();
}

TSharedPtr<const AssetProvenance::FManifestThumbnail> FProvenanceLineageViewModel::GetThumbnail(int32 InManifestIndex) const
{
	if (InManifestIndex == INDEX_NONE)
	{
		return nullptr;
	}

	if (const TSharedPtr<const AssetProvenance::FManifestThumbnail>* const Cached = ThumbnailCache.Find(InManifestIndex))
	{
		return *Cached;
	}

	const AssetProvenance::IProvenanceReader* const CurrentReader = Reader.Get();
	TOptional<AssetProvenance::FManifestThumbnail> Thumbnail = CurrentReader
		? CurrentReader->ReadManifestThumbnail(InManifestIndex)
		: TOptional<AssetProvenance::FManifestThumbnail>();

	TSharedPtr<const AssetProvenance::FManifestThumbnail> Shared;
	if (Thumbnail.IsSet())
	{
		Shared = MakeShared<AssetProvenance::FManifestThumbnail>(MoveTemp(*Thumbnail));
	}
	ThumbnailCache.Add(InManifestIndex, Shared);
	return Shared;
}
}
