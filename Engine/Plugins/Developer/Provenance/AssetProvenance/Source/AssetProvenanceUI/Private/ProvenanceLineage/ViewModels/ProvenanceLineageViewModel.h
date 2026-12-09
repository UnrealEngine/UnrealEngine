// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/Attribute.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenance
{
class IProvenanceReader;
struct FManifestThumbnail;
}

namespace UE::AssetProvenanceUI
{
/** What the provenance lineage widgets display, read from the viewer's reader. */
class FProvenanceLineageViewModel : public FNoncopyable
{
public:

	/** A null reader yields no manifests. */
	explicit FProvenanceLineageViewModel(TAttribute<const AssetProvenance::IProvenanceReader*> InReader);

	/**
	 * Returns the manifest at InRootManifestIndex of the reader and its parent chain, newest first, as they are now.
	 * Empty when there is no provenance or InRootManifestIndex names no manifest.
	 * Leaves out an empty working manifest. @see IProvenanceReader::IsEmptyWorkingManifest
	 */
	TArray<FLineageManifestItem> BuildLineage(int32 InRootManifestIndex) const;

	/** Returns the image the manifest at InManifestIndex of the reader records, read on first request. Null when it records none. */
	TSharedPtr<const AssetProvenance::FManifestThumbnail> GetThumbnail(int32 InManifestIndex) const;

private:

	const TAttribute<const AssetProvenance::IProvenanceReader*> Reader;

	/** Thumbnails already read, by manifest index of the reader. Null values are manifests recording none. */
	mutable TMap<int32, TSharedPtr<const AssetProvenance::FManifestThumbnail>> ThumbnailCache;
};
}
