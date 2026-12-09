// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/DelegateCombinations.h"
#include "MeshPartitionClusterDescInfo.h"
#include "Misc/Optional.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtr.h"

class ULevel;

namespace UE::MeshPartition
{
class AMeshPartitionCluster;

/**
* Tracks loaded clusters across editor, builder and level-instance worlds (added and removed as components register).
* Resolves clusters from the loaded actor or its World Partition descriptor.
*/
class FClusterRegistry
{
public:
	MESHPARTITIONEDITOR_API void Add(AMeshPartitionCluster& InCluster);
	MESHPARTITIONEDITOR_API void Remove(AMeshPartitionCluster& InCluster);

	/**
	* Broadcast when a cluster's loaded members need to re-resolve their shared priority layer / sub-priority, e.g. on destruction or user edit.
	*/
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnClusterResolutionChanged, const AMeshPartitionCluster&);
	static MESHPARTITIONEDITOR_API FOnClusterResolutionChanged OnClusterResolutionChanged;

	/**
	* @return The cluster at this path, as loaded into InLevel. Null when InLevel holds no copy of it.
	* @param InLevel A cluster member actor's level, to disambiguate placements. A level instance's placements each load their own copy of the cluster.
	*/
	MESHPARTITIONEDITOR_API AMeshPartitionCluster* FindLoadedCluster(const ULevel* InLevel, const FSoftObjectPath& InClusterPath) const;

	/**
	* Resolves a (loaded or unloaded) cluster's settings.
	* @return The cluster's shared settings as seen from InLevel, via the loaded actor or else its World Partition descriptor. Unset when neither is reachable.
	* @param InLevel A cluster member actor's level; see FindLoadedCluster().
	*/
	MESHPARTITIONEDITOR_API TOptional<FClusterDescInfo> FindClusterInfo(const ULevel* InLevel, const FSoftObjectPath& InClusterPath) const;

	/**
	* Resolves a (loaded or unloaded) cluster's user-facing label.
	* @return The cluster's editor label as seen from InLevel, via the loaded actor or else its World Partition descriptor. Empty when neither is reachable.
	* @param InLevel A cluster member actor's level; see FindLoadedCluster().
	*/
	MESHPARTITIONEDITOR_API FString FindClusterLabel(const ULevel* InLevel, const FSoftObjectPath& InClusterPath) const;

	/**
	* @return True if both paths name the same cluster, as determined by matching (non-empty) sub-paths -- which all placements of a cluster share.
	*/
	MESHPARTITIONEDITOR_API static bool RefersToSameCluster(const FSoftObjectPath& InClusterPath, const FSoftObjectPath& InOtherClusterPath);

	/**
	* @return Every loaded cluster placement, in unspecified order.
	*/
	MESHPARTITIONEDITOR_API TArray<AMeshPartitionCluster*> GetLoadedClusters() const;

private:
	// Loaded cluster placements, keyed by sub-path (ala RefersToSameCluster)
	TMultiMap<FString, TWeakObjectPtr<AMeshPartitionCluster>> LoadedClusters;
};
} // namespace UE::MeshPartition
#endif // WITH_EDITOR
