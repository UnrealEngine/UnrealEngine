// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionStaticMeshComponent.h"

int32 MaterialCacheTileCount = 256;
static FAutoConsoleVariableRef CVarMegaMeshMaterialCacheTileCount(
	TEXT("MegaMesh.MaterialCache.TileCount"),
	MaterialCacheTileCount,
	TEXT("The number of tiles on a given mega mesh section, effectively resolution driven by TileCount * r.MaterialCache.TileWidth")
);


namespace UE::MeshPartition
{
UMeshPartitionStaticMeshComponent::UMeshPartitionStaticMeshComponent(const FObjectInitializer& ObjectInitializer)
{
	MaterialCacheTileCount = FIntPoint(CVarMegaMeshMaterialCacheTileCount->GetInt(), CVarMegaMeshMaterialCacheTileCount->GetInt());
	bLumenHeightfield = true;
}

void UMeshPartitionStaticMeshComponent::OnRegister()
{
	Super::OnRegister();
}

void UMeshPartitionStaticMeshComponent::OnUnregister()
{
	Super::OnUnregister();
}
} // namespace UE::MeshPartition