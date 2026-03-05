// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "WorldPartition/WorldPartitionRuntimeCellTransformer.h"
#include "MeshPartitionPlatformCellTransformer.generated.h"

class ULevel;
class UDataLayerAsset;
class IWorldPartitionCell;

namespace UE::MeshPartition
{

class AMeshPartitionDataLayerContainer;

USTRUCT()
struct FStrippedDataLayerList
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<TObjectPtr<const UDataLayerAsset>> List;
};

UCLASS(meta = (DisplayName = "Mesh Partition Platform Cell Transformer"))
class UPlatformCellTransformer : public UWorldPartitionRuntimeCellTransformer
{
	GENERATED_BODY()
public:
	virtual void TransformRuntimeCell(UWorldPartitionRuntimeCell* InCell) override;
	virtual void Transform(ULevel* InLevel) override;

protected:
	static const MeshPartition::AMeshPartitionDataLayerContainer* GetDataLayerContainerForCell(const UWorldPartitionRuntimeCell* InCell);

private:
	UPROPERTY(NonPIEDuplicateTransient)
	TMap<FGuid, FStrippedDataLayerList> CellToStrippedDataLayers;
};
} // namespace UE::MeshPartition