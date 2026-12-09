// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "MeshPartitionClusterDescInfo.h"
#include "WorldPartition/WorldPartitionActorDesc.h"

class FWorldPartitionActorDescInstance;

namespace UE::MeshPartition
{
/**
* World Partition actor descriptor for AMeshPartitionCluster, mirroring the cluster's shared priority layer / sub-priority so the
* modifier descriptor cache can resolve clustered modifiers' priority layer without loading the cluster actor.
*/
class FClusterActorDesc : public FWorldPartitionActorDesc
{
public:
	const FClusterDescInfo& GetInfo() const { return Info; }

	// Returns null unless the desc belongs to an AMeshPartitionCluster.
	MESHPARTITIONEDITOR_API static const FClusterActorDesc* GetFromActorDescInstance(const FWorldPartitionActorDescInstance& InActorDescInstance);

protected:
	//~ Begin FWorldPartitionActorDesc Interface.
	MESHPARTITIONEDITOR_API virtual void Init(const AActor* InActor) override;
	MESHPARTITIONEDITOR_API virtual bool Equals(const FWorldPartitionActorDesc* Other) const override;
	virtual uint32 GetSizeOf() const override { return sizeof(MeshPartition::FClusterActorDesc); }
	MESHPARTITIONEDITOR_API virtual void Serialize(FArchive& Ar) override;
	//~ End FWorldPartitionActorDesc Interface.

private:
	FClusterDescInfo Info;
};
} // namespace UE::MeshPartition
#endif // WITH_EDITOR
