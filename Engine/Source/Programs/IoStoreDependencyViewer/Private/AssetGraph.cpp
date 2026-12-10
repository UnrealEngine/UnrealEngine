// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetGraph.h"

#include "IoStoreLoader.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"

int32 IAssetGraph::GetAssetCount() const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	return GetAllAssetsUnlocked().Num();
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::FindAssetByPackageId(const FPackageId& PackageId) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	const TSharedPtr<FIoStoreAssetInfo>* Found = GetPackageIdToAssetUnlocked().Find(PackageId);
	return Found ? *Found : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::FindAssetByPackageId(
	const FPackageId& PackageId,
	EContainerVariantPreference Preference) const
{
	// One lock for both steps: taking it twice would let the graph change between the lookup and
	// the variant resolution, which is the kind of gap that is invisible at the call site.
	FAssetGraphReadLock Lock = AcquireReadLock();
	const TSharedPtr<FIoStoreAssetInfo>* Found = GetPackageIdToAssetUnlocked().Find(PackageId);
	return Found ? ResolvePreferredVariantUnlocked(*Found, Preference) : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::FindAssetByChunkId(const FIoChunkId& ChunkId) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	const TSharedPtr<FIoStoreAssetInfo>* Found = GetChunkIdToAssetUnlocked().Find(ChunkId);
	return Found ? *Found : nullptr;
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::ResolvePreferredVariant(
	const TSharedPtr<FIoStoreAssetInfo>& InAsset,
	EContainerVariantPreference Preference) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	return ResolvePreferredVariantUnlocked(InAsset, Preference);
}

TArray<FAssetDependency> IAssetGraph::GetReferencersFor(const FPackageId& PackageId) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	if (const TArray<FAssetDependency>* Found = GetPackageIdToReferencersUnlocked().Find(PackageId))
	{
		// Copied, not referenced: one package's referencers, not the whole map, and the caller
		// keeps it after the lock drops.
		return *Found;
	}
	return {};
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::FindAssetByPackageName(const FString& PackageName) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : GetAllAssetsUnlocked())
	{
		if (Asset.IsValid() && Asset->PackageName == PackageName)
		{
			return Asset;
		}
	}
	return nullptr;
}

void IAssetGraph::ForEachAsset(TFunctionRef<void(const TSharedPtr<FIoStoreAssetInfo>&)> Visitor) const
{
	FAssetGraphReadLock Lock = AcquireReadLock();
	for (const TSharedPtr<FIoStoreAssetInfo>& Asset : GetAllAssetsUnlocked())
	{
		Visitor(Asset);
	}
}

TSharedPtr<FIoStoreAssetInfo> IAssetGraph::ResolvePreferredVariantUnlocked(
	const TSharedPtr<FIoStoreAssetInfo>& InAsset,
	EContainerVariantPreference Preference) const
{
	if (!InAsset.IsValid())
	{
		return InAsset;
	}

	const bool bIsOnDemand = InAsset->IsOnDemandContainer();
	const bool bWantOnDemand = (Preference == EContainerVariantPreference::OnDemandToc);
	if (bIsOnDemand == bWantOnDemand)
	{
		return InAsset;
	}

	// ContainerChunkMaps is keyed by the display name including extension, so the twin
	// is the same base name under the other extension. Built on the stack because the
	// Container Dependencies graph resolves every dependency edge of the build through here.
	TStringBuilder<256> TwinName;
	TwinName << FPathViews::GetBaseFilenameWithPath(InAsset->ContainerName)
		<< (bWantOnDemand ? TEXTVIEW(".uondemandtoc") : TEXTVIEW(".utoc"));
	const FStringView TwinNameView = TwinName.ToView();

	const TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>>& ChunkMaps = GetContainerChunkMapsUnlocked();
	if (const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>* TwinMap =
			ChunkMaps.FindByHash(GetTypeHash(TwinNameView), TwinNameView))
	{
		if (const TSharedPtr<FIoStoreAssetInfo>* Twin = TwinMap->Find(InAsset->ChunkId))
		{
			return *Twin;
		}
	}

	return InAsset;
}
