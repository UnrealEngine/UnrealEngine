// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/IntVector.h"

struct FMaterialCacheFieldSource;

#define UE_API ENGINE_API

struct FMaterialCacheFieldLeafTreeLattice
{
	/** Source depth one cell spans */
	int32 Depth = 0;

	/** Lattice cell at the cell grid's min corner */
	FIntVector Origin = FIntVector::ZeroValue;

	/** Cells per axis */
	FIntVector CellGrid = FIntVector::ZeroValue;
};

struct FMaterialCacheFieldLeafTreeBake
{
	/** Lattice table and extension slots */
	TArray<FUintVector4> Slots;

	/** Corner records of every leaf */
	TArray<FUintVector4> Records;

	/** Channel values clamped into [0, 1] */
	int32 OutOfRangeCount = 0;
};

struct FMaterialCacheFieldLeafTreeLeaf
{
	/** Levels below the lattice cell */
	int32 Depth = 0;

	/** Octree cell within the lattice cell at Depth */
	FIntVector Cell = FIntVector::ZeroValue;

	/** Record index */
	int32 Record = 0;
};

UE_API bool BuildMaterialCacheFieldLeafTree(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldLeafTreeLattice& Lattice, FMaterialCacheFieldLeafTreeBake& OutBake);

UE_API void DecodeMaterialCacheFieldLeafTreeCell(TConstArrayView<FUintVector4> Slots, int32 Cell, TArray<FMaterialCacheFieldLeafTreeLeaf>& OutLeaves);

#undef UE_API
