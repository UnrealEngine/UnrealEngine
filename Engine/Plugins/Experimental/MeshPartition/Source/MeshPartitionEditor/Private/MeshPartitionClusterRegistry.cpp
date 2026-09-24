// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionClusterRegistry.h"

#if WITH_EDITOR
#include "Engine/Level.h"
#include "Engine/World.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionClusterActorDesc.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace UE::MeshPartition
{
FClusterRegistry::FOnClusterResolutionChanged FClusterRegistry::OnClusterResolutionChanged;

bool FClusterRegistry::RefersToSameCluster(const FSoftObjectPath& InClusterPath, const FSoftObjectPath& InOtherClusterPath)
{
	const FString& SubPath = InClusterPath.GetSubPathString();
	return !SubPath.IsEmpty() && SubPath == InOtherClusterPath.GetSubPathString();
}

void FClusterRegistry::Add(AMeshPartitionCluster& InCluster)
{
	const FSoftObjectPath ClusterPath(&InCluster);
	const FString& Key = ClusterPath.GetSubPathString();
	if (!Key.IsEmpty())
	{
		LoadedClusters.AddUnique(Key, &InCluster);
	}
}

void FClusterRegistry::Remove(AMeshPartitionCluster& InCluster)
{
	const FSoftObjectPath ClusterPath(&InCluster);
	LoadedClusters.RemoveSingle(ClusterPath.GetSubPathString(), &InCluster);
}

AMeshPartitionCluster* FClusterRegistry::FindLoadedCluster(const ULevel* InLevel, const FSoftObjectPath& InClusterPath) const
{
	const FString& Key = InClusterPath.GetSubPathString();
	if (InLevel == nullptr || Key.IsEmpty())
	{
		return nullptr;
	}

	for (auto CandidateIt = LoadedClusters.CreateConstKeyIterator(Key); CandidateIt; ++CandidateIt)
	{
		AMeshPartitionCluster* Cluster = CandidateIt.Value().Get();
		// Other clusters under the same key are always in other levels, since two actors in one level cannot share a name.
		if (Cluster != nullptr && Cluster->GetLevel() == InLevel)
		{
			return Cluster;
		}
	}

	return nullptr;
}

TOptional<FClusterDescInfo> FClusterRegistry::FindClusterInfo(const ULevel* InLevel, const FSoftObjectPath& InClusterPath) const
{
	// Prefer the loaded actor's info, which includes any unsaved edits
	if (const AMeshPartitionCluster* Cluster = FindLoadedCluster(InLevel, InClusterPath))
	{
		FClusterDescInfo Info;
		Info.PriorityLayer = Cluster->GetPriorityLayer();
		Info.SubPriority = Cluster->GetSubPriority();
		return Info;
	}

	// Check the world-partition container for an unloaded cluster's ActorDesc
	const UWorld* AskingWorld = InLevel ? InLevel->GetWorld() : nullptr;
	UWorldPartition* WorldPartition = AskingWorld ? AskingWorld->GetWorldPartition() : nullptr;
	if (WorldPartition != nullptr && !InClusterPath.IsNull())
	{
		if (const FWorldPartitionActorDescInstance* DescInstance = WorldPartition->GetActorDescInstanceByPath(InClusterPath))
		{
			if (const FClusterActorDesc* ClusterDesc = FClusterActorDesc::GetFromActorDescInstance(*DescInstance))
			{
				return ClusterDesc->GetInfo();
			}
		}
	}

	return {};
}
} // namespace UE::MeshPartition
#endif // WITH_EDITOR
