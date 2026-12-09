// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Read/ManifestStoreReaderC2PA.h"

#include "Dom/JsonObject.h"
#include "Templates/UnrealTemplate.h"

#if WITH_C2PA
#include "Provenance/Store/WorkingStoreUtils.h"
#endif // WITH_C2PA

namespace UE::ProvenanceC2PA::ManifestStoreReaderDetail
{
/** @return The image InRef names, read out of InSource, or unset if either is missing or the store cannot produce it. */
static TOptional<AssetProvenance::FManifestThumbnail> ReadThumbnail(const FThumbnailRefC2PA& InRef, const FManifestStoreSourceC2PA* InSource)
{
#if WITH_C2PA
	if (!InSource || InRef.Identifier.IsEmpty())
	{
		return {};
	}

	TArray<uint8> Bytes;
	if (!WorkingStoreUtils::ReadStoreResource(*InSource, InRef.Identifier, Bytes) || Bytes.IsEmpty())
	{
		return {};
	}

	return AssetProvenance::FManifestThumbnail{ MoveTemp(Bytes), InRef.MimeType };
#else
	return {};
#endif
}
}

namespace UE::ProvenanceC2PA
{
FManifestStoreReaderC2PA::FManifestStoreReaderC2PA(FReadManifestsC2PA InManifests)
	: Manifests(MoveTemp(InManifests))
{
}

int32 FManifestStoreReaderC2PA::NumManifests() const
{
	RefreshManifests();
	return Manifests.GenericReaders.Num();
}

int32 FManifestStoreReaderC2PA::GetActiveManifestIndex() const
{
	RefreshManifests();
	return Manifests.ActiveIndex;
}

bool FManifestStoreReaderC2PA::IsEmptyWorkingManifest(int32 InIndex) const
{
	// Every manifest in a store was signed.
	return false;
}

int32 FManifestStoreReaderC2PA::GetParentManifestIndex(int32 InIndex) const
{
	RefreshManifests();

	// Worked out when the list was built rather than by walking the store again here, which is what lets one answer cover
	// both a signed manifest that names its parent by label and one still being recorded that can name nothing at all.
	//
	// A parent naming a version the list does not hold reads the same as no parent, which is what a truncated chain looks
	// like and what there is to point at either way.
	return Manifests.ParentIndices.IsValidIndex(InIndex) ? Manifests.ParentIndices[InIndex] : INDEX_NONE;
}

bool FManifestStoreReaderC2PA::IsUnrealGeneratedManifest(int32 InIndex) const
{
	RefreshManifests();
	return Manifests.UnrealReaders.IsValidIndex(InIndex) && Manifests.UnrealReaders[InIndex].IsValid();
}

const AssetProvenance::IGenericManifestReader* FManifestStoreReaderC2PA::GetGenericManifestReader(int32 InIndex) const
{
	RefreshManifests();
	return Manifests.GenericReaders.IsValidIndex(InIndex) ? Manifests.GenericReaders[InIndex].Get() : nullptr;
}

const AssetProvenance::IUnrealManifestReader* FManifestStoreReaderC2PA::GetUnrealManifestReader(int32 InIndex) const
{
	RefreshManifests();
	return Manifests.UnrealReaders.IsValidIndex(InIndex) ? Manifests.UnrealReaders[InIndex].Get() : nullptr;
}

int32 FManifestStoreReaderC2PA::GetIngredientManifestIndex(int32 InManifestIndex, int32 InActionIndex, int32 InIngredientIndex) const
{
	RefreshManifests();

	if (!Manifests.IngredientManifestLabels.IsValidIndex(InManifestIndex))
	{
		return INDEX_NONE;
	}

	const TArray<TArray<FString>>& PerAction = Manifests.IngredientManifestLabels[InManifestIndex];
	if (!PerAction.IsValidIndex(InActionIndex) || !PerAction[InActionIndex].IsValidIndex(InIngredientIndex))
	{
		return INDEX_NONE;
	}

	const int32 Index = ReadManifests::FindManifestIndex(Manifests.Labels, PerAction[InActionIndex][InIngredientIndex]);

	// A manifest naming itself is malformed, and following it would never leave it.
	return Index == InManifestIndex ? INDEX_NONE : Index;
}

TOptional<AssetProvenance::FManifestThumbnail> FManifestStoreReaderC2PA::ReadManifestThumbnail(int32 InIndex) const
{
	RefreshManifests();

	if (!Manifests.ThumbnailRefs.IsValidIndex(InIndex) || !Manifests.Sources.IsValidIndex(InIndex))
	{
		return {};
	}

	if (const TOptional<AssetProvenance::FManifestThumbnail>* const Cached = Manifests.ThumbnailCache.Find(InIndex))
	{
		return *Cached;
	}

	TOptional<AssetProvenance::FManifestThumbnail> Thumbnail = ManifestStoreReaderDetail::ReadThumbnail(
		Manifests.ThumbnailRefs[InIndex], Manifests.Sources[InIndex].Get()
		);
	Manifests.ThumbnailCache.Add(InIndex, Thumbnail);
	return Thumbnail;
}
}
