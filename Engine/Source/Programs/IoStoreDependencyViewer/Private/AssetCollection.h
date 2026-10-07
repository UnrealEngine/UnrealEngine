// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoContainerHeader.h"

class FIoContainerMetaReader;
struct FIoStoreAssetInfo;
struct FAssetDependency;
// Defined in IoStoreLoader.h, which includes this header -- forward-declared here to
// keep the include one-directional.
enum class EContainerVariantPreference : uint8;

/**
 * Cross-container result store for the IoStoreDependencyViewer loader.
 *
 * Owns every map that spans containers (the flat asset list, the chunkId and
 * packageId lookups, the reverse-referencer index, and the per-container
 * chunkId maps used to resolve dep sizes back to the same container).
 *
 * Per-container concerns (the IoStoreReaderAdapter, the FIoContainerHeader
 * bytes, the staged LocalAssets array, the staged LocalChunkMap) belong to
 * the loader's container-load task and are passed into the methods below at
 * publish time. Keeping that split was the point of the 55220889 race fix —
 * this class makes the boundary an object instead of a convention.
 *
 * All mutating methods take the DataLock internally. Reads through the
 * accessor methods are unlocked and assume the caller is sequenced with
 * loading (the panel / JSON export run only after the load completes).
 */
class FAssetCollection
{
public:
	FAssetCollection() = default;

	/** Drop every entry. Safe to call between loads. */
	void Empty();

	/**
	 * Move the per-container LocalAssets into the flat AllAssets / ChunkIdToAsset
	 * tables, and stash a copy of LocalChunkMap under DisplayContainerName so
	 * ComputeInclusiveSizes can resolve same-container deps later. LocalAssets
	 * is consumed; LocalChunkMap is copied (the caller still needs it to pass
	 * into ProcessContainerHeader).
	 */
	void RegisterContainerAssets(
		const FString& DisplayContainerName,
		TArray<TSharedPtr<FIoStoreAssetInfo>>&& LocalAssets,
		const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& LocalChunkMap);

	/**
	 * Walk the container header's PackageIds + StoreEntries, populate each
	 * matched asset's HardDependencies / SoftDependencies, and update
	 * PackageIdToAsset / PackageIdToReferencers.
	 *
	 * LocalChunkMap must be the calling container's own chunkId->asset map (the
	 * one passed to RegisterContainerAssets, or a copy retained for retry).
	 * Looking up via this per-container map (instead of the shared
	 * ChunkIdToAsset) is what prevents the EnumerateChunks publish race.
	 */
	void ProcessContainerHeader(
		const FIoContainerHeader& Header,
		const FString& ContainerName,
		const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& LocalChunkMap,
		const TSharedPtr<FIoContainerMetaReader>& MetaReader);

	/**
	 * Rebuild PackageIdToAsset deterministically. Container load tasks complete
	 * in non-deterministic order so the natural last-writer-wins .Add inside
	 * ProcessContainerHeader yields a different winner across runs. Sort by
	 * (ContainerName, ChunkId) ascending and rebuild last-wins — the
	 * lexicographically last container (e.g. ".utoc" beats ".o.utoc") becomes
	 * the canonical asset for the packageId, and cross-container dep size
	 * fallback is stable. Also drops duplicate referencer entries, which arise
	 * when several containers list the same package.
	 *
	 * Run once after all container loads finish, before ComputeInclusiveSizes.
	 */
	void Canonicalize();

	/**
	 * Roll up transitive InclusiveSize / InclusiveCompressedSize on every
	 * AllAssets entry. Dep targets are resolved per-container first (via
	 * ContainerChunkMaps[Root->ContainerName]) and fall back to the canonical
	 * PackageIdToAsset only for cross-container deps. Not thread-safe to call
	 * concurrently with loading.
	 */
	void ComputeInclusiveSizes();

	// ------------------------------------------------------------------------
	// Read accessors. The loader's existing public API forwards to these so
	// the GUI / CLI export / script runner / dep-graph panel call sites remain
	// unchanged.
	// ------------------------------------------------------------------------

	/**
	 * Tie-breaker for chunks that exist in both a .utoc and its same-named
	 * .uondemandtoc twin: return the variant of InAsset that lives in the preferred
	 * container type. Returns InAsset unchanged when it is already the preferred
	 * variant or when no twin exists, so a chunk present in only one of the pair
	 * always resolves to the one that exists.
	 *
	 * Resolved by swapping the container-name extension and re-looking up the same
	 * ChunkId in ContainerChunkMaps, so it costs one map lookup and no extra storage.
	 */
	TSharedPtr<FIoStoreAssetInfo> ResolvePreferredVariant(
		const TSharedPtr<FIoStoreAssetInfo>& InAsset,
		EContainerVariantPreference Preference) const;

	FCriticalSection& GetDataLock() const { return DataLock; }

	const TArray<TSharedPtr<FIoStoreAssetInfo>>& GetAllAssets() const { return AllAssets; }
	const TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>& GetChunkIdToAsset() const { return ChunkIdToAsset; }
	const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>& GetPackageIdToAsset() const { return PackageIdToAsset; }
	const TMap<FPackageId, TArray<FAssetDependency>>& GetPackageIdToReferencers() const { return PackageIdToReferencers; }
	// Mutable accessor for the post-load dep-name resolution pass — the loader
	// walks every Referencer and fills in its PackageName once. Single-threaded
	// at that point, so the lock isn't held. Don't use this for anything else.
	TMap<FPackageId, TArray<FAssetDependency>>& GetMutablePackageIdToReferencersForResolve() { return PackageIdToReferencers; }

private:
	TArray<TSharedPtr<FIoStoreAssetInfo>> AllAssets;
	TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>> ChunkIdToAsset;
	TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>> PackageIdToAsset;
	TMap<FPackageId, TArray<FAssetDependency>> PackageIdToReferencers;
	// Per-container chunkId->asset map, keyed by ContainerName (incl. extension,
	// matching FIoStoreAssetInfo::ContainerName). ComputeInclusiveSizes uses it
	// so each asset's transitive walk resolves dep chunkIds to the variant in
	// its OWN container first — avoids the optional/.o vs primary/.utoc race
	// where the same packageId lives in two containers with slightly different
	// on-disk sizes.
	TMap<FString, TMap<FIoChunkId, TSharedPtr<FIoStoreAssetInfo>>> ContainerChunkMaps;
	mutable FCriticalSection DataLock;
};
