// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR || defined(__INTELLISENSE__)

#include "AssetRegistry/IAssetRegistry.h"
#include "UObject/ReferenceChainSearch.h"

#include "Insights/ObjectProfiler/IAssetInfoProvider.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights::ObjectProfiler
{

enum class EScanState : uint8
{
	None = 0,
	AssetRegistry = 1 << 0,
	ReferenceChainSearch = 1 << 1,
};

ENUM_CLASS_FLAGS(EScanState);

struct FDependencyChainActorInfo
{
	EScanState ScanState = EScanState::None;
	TArray<FActorInfo, TInlineAllocator<1>> Info;

	void Reset()
	{
		ScanState = EScanState::None;
		Info.Reset();
	}
};

struct FPackageDependencyStackFrame
{
	FDependencyChainActorInfo ActorInfo;
	FAssetIdentifier AssetId;
	int32 StartIndex = INDEX_NONE;
	int32 CurrIndex = INDEX_NONE;
	int32 EndIndex = INDEX_NONE;
	TBitArray<> TargetHitMask;
	bool bHit = false;
};
	
/**
 * Helper class for building a package dependency map.
 * See BuildPackageDependencyMap() for details.
 */
class FBuildPackageDependencyMapBuilder
{
public:
	FBuildPackageDependencyMapBuilder(TSoftObjectPtr<UWorld> InRootPackage, const TArray<FName>& InTargetPackageNames);

	TMap<FName, TSet<FActorInfo>> Execute();

private:
	TSoftObjectPtr<UWorld> RootPackage;
	const TArray<FName> TargetPackageNames;

	IAssetRegistry& AssetRegistry;
	const int32 NumTargetPackages;
	TArray<TSet<FActorInfo>> TargetPackageActorInfos;
	TMap<FName, int32> TargetPackageIndices;

	TArray<FAssetData> Assets;                            // Scratch for FAssetData results for registry queries during actor scans
	TArray<UObject*> AssetObjects;                        // Scratch for resolved UObject* instances for internal reference-chain scans
	TArray<FAssetIdentifier> Dependencies;                // Flat list of all dependencies discovered on the current path
	TArray<FPackageDependencyStackFrame> Stack;           // DFS stack frames, one per package on the current path
	TSet<FAssetIdentifier> CurrentPath;                   // Set of nodes on the current DFS path (for cycle detection)
	TArray<TBitArray<>> TargetHitMasksCache;              // Cache of unique hit-mask patterns (one bit-array per visited pattern)
	TMap<uint32, TArray<int32>> TargetHitMaskHashBuckets; // Hash buckets to speed up lookups into TargetHitMasksCache.

	// Records visit status per AssetId:
	//   INDEX_NONE = no targets in this subtree,
	//   else = index into TargetHitMasksCache of which targets were hit.
	TMap<FAssetIdentifier, int32> VisitedNodes;

	UWorld* RootWorld = nullptr;
	const FStringView ExternalActorsFolderName = FPackagePath::GetExternalActorsFolderName();

	TConstArrayView<FActorInfo> ScanChainForExternalActors();

	TConstArrayView<FActorInfo> ScanChainForInternalActors();

	TConstArrayView<FActorInfo> ScanChainForActors();

	/**
		* Attempts to extract an actor from a reference chain.
		* Walks the chain from root to target, looking for RootWorld followed by an Actor.
		* @param RefChain The reference chain to process
		* @param RootWorld The world to search within
		* @return Actor info if found, empty optional otherwise
		*/
	static TOptional<FActorInfo> TryExtractActorFromChain(const FReferenceChainSearch::FReferenceChain& RefChain, const UWorld* RootWorld);

	/**
		* Performs batched internal actor search using FReferenceChainSearch for all targets without actors.
		* This builds a complete reference graph and searches backwards from target packages to find actor references.
		*/
	void PerformBatchedReferenceChainSearch(TSet<int32>& TargetIndicesNeedingSearch);

	int32 FindOrCreateBitmaskIndex(const TBitArray<>& Bitmask);
};

} // namespace UE::Insights::ObjectProfiler

#undef UE_API

#endif // WITH_EDITOR || defined(__INTELLISENSE__)