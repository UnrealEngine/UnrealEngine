// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
// TMap<FPackageId, ...> below needs the complete type; the IO headers only
// forward-declare it. Relying on another header to have pulled it in is what makes a
// file like this compile in unity and fail non-unity.
#include "IO/PackageId.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoContainerHeader.h"
#include "AssetDependency.h"
#include "AssetGraph.h"

class FAssetCollection;
struct FIoStoreAssetInfo;

/**
 * The asset graph after a load has finished: never written again.
 *
 * FAssetCollection is the loading phase -- worker tasks fill it and Canonicalize() empties and
 * rebuilds its maps, so every read of it has to hold DataLock and every reference into it can be
 * invalidated. This is the loaded phase, and the split is the point: a view is built once, by
 * moving the containers out of the collection, and handed out as TSharedRef<const FLoadedAssetView>.
 *
 * What that buys:
 *  - The borrowed-pointer race becomes unwritable. Consumers hold a shared reference to an object
 *    that nothing mutates, instead of raw pointers into maps a loader thread may rehash.
 *  - A reload cannot pull the ground out from under a consumer. The next load builds a new
 *    collection and publishes a new view; whoever still holds the old one keeps a valid graph
 *    until they drop it.
 *  - The lock-hold-time problem goes away rather than being tuned. Canonicalize()'s sort over
 *    ~4.5M assets runs on a collection nobody else can see yet, so it needs no lock at all, and
 *    reads of a published view need none either.
 *
 * Const by construction: there are no mutators, and the only way to build one is to move a
 * finished collection in. That covers the containers. It does not extend to the assets they
 * point at -- IAssetGraph hands back TSharedPtr<FIoStoreAssetInfo>, whose fields remain
 * writable -- so the guarantee is that nothing mutates them after publication, not that the
 * type prevents it. See the note on IAssetGraph for why, and what enforcing it would cost.
 */
class FLoadedAssetView : public IAssetGraph
{
public:
	/**
	 * Takes the finished collection's containers by move. The source collection is left empty and
	 * must not be published again -- the loader allocates a fresh one for the next load.
	 *
	 * Call this only after the load pipeline is done with the collection: Canonicalize(), then
	 * dependency-name resolution (which still mutates referencers), then ComputeInclusiveSizes().
	 */
	explicit FLoadedAssetView(FAssetCollection&& Source);

	/** The empty view, returned before the first load so callers never face a null. */
	static TSharedRef<const FLoadedAssetView> Empty();

protected:
	// Immutable once built, so reads need no lock at all. This is the whole difference
	// between the two phases.
	FCriticalSection* GetReadLock() const override { return nullptr; }

	// Protected like the collection's, even though reading them directly would in fact be safe
	// here. Keeping one shape for both phases means a consumer written against the view cannot
	// quietly acquire a habit that is wrong on a collection.
	const TArray<TSharedPtr<FIoStoreAssetInfo>>& GetAllAssetsUnlocked() const override { return AllAssets; }
	const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& GetChunkIdToAssetUnlocked() const override { return ChunkIdToAsset; }
	const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& GetPackageIdToAssetUnlocked() const override { return PackageIdToAsset; }
	const TMap<FPackageId, TArray<FAssetDependency>>& GetPackageIdToReferencersUnlocked() const override { return PackageIdToReferencers; }
	const TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>>& GetContainerChunkMapsUnlocked() const override { return ContainerChunkMaps; }

private:
	/** Only Empty() uses this; everything else moves a collection in. */
	FLoadedAssetView() = default;

	TArray<TSharedPtr<FIoStoreAssetInfo>> AllAssets;
	TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> ChunkIdToAsset;
	TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> PackageIdToAsset;
	TMap<FPackageId, TArray<FAssetDependency>> PackageIdToReferencers;
	TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>> ContainerChunkMaps;
};
