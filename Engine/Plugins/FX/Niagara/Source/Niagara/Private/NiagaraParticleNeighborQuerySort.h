// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderGraphFwd.h"

class FRDGBuilder;

// Counting sort dispatch functions for NiagaraDataInterfaceParticleNeighborQuery.
// Called from PostStage after the output stage has written cell assignments.
namespace NiagaraParticleNeighborQuerySort
{
	// Pass 2: Build histogram — count particles per cell
	void Histogram(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef CellIdSRV, FRDGBufferUAVRef CellCountUAV, uint32 NumSlots);

	// Pass 3: Exclusive prefix sum over cell counts
	void PrefixSum(FRDGBuilder& GraphBuilder, FRDGBufferUAVRef CellCountUAV, FRDGBufferUAVRef CellOffsetUAV, uint32 NumCells);

	// Pass 4: Scatter sorted particle indices
	void Scatter(FRDGBuilder& GraphBuilder, FRDGBufferSRVRef CellIdSRV, FRDGBufferUAVRef CellOffsetUAV, FRDGBufferUAVRef ParticleListUAV, uint32 NumSlots, uint32 MaxCellsPerParticle);
}
