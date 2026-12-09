// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "EntityStreamingContainerInterface.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Math/StaticSpatialIndex.h"

class FEntityStreamingFilterStates;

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
	virtual bool HasStreamedCells() const override;
	virtual bool HasPendingFilterChange() const override;
	virtual void GetCellsInTransit(TArray<FStreamingCellInstance*>& OutCells) override;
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

	/**
	 * Set by GatherIntersectingCells(): true when a cell that can be unloaded (a spatial cell, or a cell with streaming filters) was not unloaded.
	 * A cell that leaves Unloaded after a gather is counted in NumTransitioningCells until it is unloaded again or a later gather has seen it, and that count keeps the container gathered.
	 */
	bool bHasStreamedCells = false;

	/** True when every prerequisite of the cell is in the scene, which the cell needs to enter it. */
	bool CanInitCellInstance(const FStreamingCellInstance& InStreamingCellInstance) const;

	/** The frame of the last GatherIntersectingCells(): what LoadFrame and InitFrame are compared to. */
	uint32 GatherFrame = 0;

	/** Evaluates the filter state of every cell again when a filter state changed. */
	void UpdateFilterStates();

	TSharedPtr<FEntityStreamingFilterStates> FilterStates;
	uint32 FilterStatesGeneration = MAX_uint32;

	/** The generation of the filter states the last GatherIntersectingCells() applied: what HasPendingFilterChange() compares. Not set by InitStreaming(), so a container with filters is gathered once. */
	uint32 GatheredFilterStatesGeneration = MAX_uint32;
	bool bHasFilters = false;
	bool bReportedUnsetFilters = false;
};