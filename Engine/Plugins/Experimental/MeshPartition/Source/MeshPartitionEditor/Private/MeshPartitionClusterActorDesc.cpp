// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionClusterActorDesc.h"

#if WITH_EDITOR
#include "MeshPartitionCluster.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace UE::MeshPartition
{
void FClusterDescInfo::Serialize(FArchive& Ar)
{
	Ar << PriorityLayer;
	Ar << SubPriority;
}

const FClusterActorDesc* FClusterActorDesc::GetFromActorDescInstance(const FWorldPartitionActorDescInstance& InActorDescInstance)
{
	// AMeshPartitionCluster's descs are always/only FClusterActorDesc
	const UClass* NativeClass = InActorDescInstance.GetActorNativeClass();
	if (NativeClass == nullptr || !NativeClass->IsChildOf(AMeshPartitionCluster::StaticClass()))
	{
		return nullptr;
	}

	return static_cast<const FClusterActorDesc*>(InActorDescInstance.GetActorDesc());
}

void FClusterActorDesc::Init(const AActor* InActor)
{
	FWorldPartitionActorDesc::Init(InActor);

	if (!bIsDefaultActorDesc)
	{
		const MeshPartition::AMeshPartitionCluster* Cluster = CastChecked<MeshPartition::AMeshPartitionCluster>(InActor);

		Info.PriorityLayer = Cluster->GetPriorityLayer();
		Info.SubPriority = Cluster->GetSubPriority();
	}
}

void FClusterActorDesc::Serialize(FArchive& Ar)
{
	FWorldPartitionActorDesc::Serialize(Ar);

	if (!bIsDefaultActorDesc)
	{
		Info.Serialize(Ar);
	}
}

bool FClusterActorDesc::Equals(const FWorldPartitionActorDesc* Other) const
{
	if (FWorldPartitionActorDesc::Equals(Other))
	{
		const FClusterActorDesc* ClusterActorDesc = static_cast<const FClusterActorDesc*>(Other);
		return Info == ClusterActorDesc->Info;
	}

	return false;
}
} // namespace UE::MeshPartition
#endif // WITH_EDITOR
