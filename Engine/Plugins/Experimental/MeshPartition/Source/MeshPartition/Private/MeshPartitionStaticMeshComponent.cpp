// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
