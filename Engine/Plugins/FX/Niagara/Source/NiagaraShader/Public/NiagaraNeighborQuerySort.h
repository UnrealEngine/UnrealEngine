// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderGraphFwd.h"

class FRDGBuilder;

// Counting sort dispatch functions for NiagaraDataInterfaceNeighborQuery.
// Called from PostStage after the output stage has written cell assignments.
namespace NiagaraNeighborQuerySort
{
	// Pass 2: Build histogram — count particles per cell
	NIAGARASHADER_API void Histogram(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef CellIdSRV, FRDGBufferUAVRef CellCountUAV, uint32 NumSlots);

	// Pass 3: Exclusive prefix sum over cell counts
	NIAGARASHADER_API void PrefixSum(FRDGBuilder& GraphBuilder, FRDGBufferUAVRef CellCountUAV, FRDGBufferUAVRef CellOffsetUAV, uint32 NumCells);

	// Pass 4: Scatter sorted particle indices (and AcquireTag satellite data)
	// When bHasPersistentIDBuffers is false, particle index is derived from slot / MaxCellsPerParticle
	// and AcquireTag is not carried.
	NIAGARASHADER_API void Scatter(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef CellIdSRV, FRDGBufferSRVRef ParticleIdIndexSRV, FRDGBufferUAVRef CellOffsetUAV, FRDGBufferUAVRef ParticleListUAV, FRDGBufferSRVRef AcquireTagSRV, FRDGBufferUAVRef AcquireTagListUAV, uint32 NumSlots, uint32 MaxCellsPerParticle, bool bHasPersistentIDBuffers);
}
