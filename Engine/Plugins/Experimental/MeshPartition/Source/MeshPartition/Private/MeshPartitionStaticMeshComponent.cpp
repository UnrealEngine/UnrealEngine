// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionStaticMeshComponent.h"

namespace UE::MeshPartition
{
UMeshPartitionStaticMeshComponent::UMeshPartitionStaticMeshComponent(const FObjectInitializer& ObjectInitializer)
{
	bLumenHeightfield = true;
}

void UMeshPartitionStaticMeshComponent::OnRegister()
{
	Super::OnRegister();
}

FBox UMeshPartitionStaticMeshComponent::GetMeshBoundsWithoutSkirt() const
{
	return LocalMeshBoundsWithoutSkirt.IsValid ? LocalMeshBoundsWithoutSkirt.TransformBy(GetComponentTransform()) : Bounds.GetBox();
}

#if WITH_EDITOR
FBox UMeshPartitionStaticMeshComponent::GetStreamingBounds() const
{
	return GetStaticMesh() ? GetMeshBoundsWithoutSkirt() : FBox(ForceInit);
}
#endif

void UMeshPartitionStaticMeshComponent::OnUnregister()
{
	Super::OnUnregister();
}
} // namespace UE::MeshPartition
