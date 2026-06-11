// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EntityStreamingContainerInterface.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Math/StaticSpatialIndex.h"

class FEntityStreamingContainerSpatialIndex : public IEntityStreamingContainerInterface
{
public:
	FEntityStreamingContainerSpatialIndex(UEntityStreamingAssetUserData* InEntityStreamingAssetUserData);
	virtual ~FEntityStreamingContainerSpatialIndex() = default;

	//~Begin IEntityStreamingContainerInterface interface
	virtual void InitStreaming(EStreamingGenerationType InType) override;
	virtual void GatherIntersectingCells(uint32 InUpdateStreamingTaskFrame, TSet<FStreamingCellInstance*>& InOutUnloadedIntersectingSet, TSet<FStreamingCellInstance*>& InOutInitializedNonIntersectingSet) override;
	virtual bool CanLoadCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const override;
	virtual bool CanUninitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const override;
	//~End IEntityStreamingContainerInterface interface

#if UE_ENABLE_DEBUG_DRAWING
	virtual void DebugDraw() override;
#endif // UE_ENABLE_DEBUG_DRAWING

private:
	using FStaticSpatialIndexSorter = FStaticSpatialIndex::TNodeSorterHilbert<FStaticSpatialIndex::FSpatialIndexProfile3D, 65536>;
	using FStaticSpatialIndexType = TStaticSpatialIndexRTree<int32, FStaticSpatialIndexSorter, FStaticSpatialIndex::FSpatialIndexProfile3D>;

	TArray<FStreamingCellInstance> StreamingCells;
	TArray<int32> NonSpatialIndex;
	TUniquePtr<FStaticSpatialIndexType> SpatialIndex;
};