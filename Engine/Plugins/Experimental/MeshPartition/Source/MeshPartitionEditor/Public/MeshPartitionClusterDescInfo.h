// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR
#include "UObject/NameTypes.h"

class FArchive;

namespace UE::MeshPartition
{
/** Shared cluster settings mirrored into the actor descriptor so they can be read without loading the AMeshPartitionCluster actor; serialized by FClusterActorDesc. */
struct FClusterDescInfo
{
	/** Shared priority layer for the cluster. */
	FName PriorityLayer;

	/** Shared sub-priority for the cluster. */
	double SubPriority = 0.0;

	void Serialize(FArchive& Ar);
	bool operator==(const FClusterDescInfo& Other) const = default;
};
} // namespace UE::MeshPartition
#endif // WITH_EDITOR
