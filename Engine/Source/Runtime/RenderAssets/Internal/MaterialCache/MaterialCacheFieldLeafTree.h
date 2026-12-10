// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/IntVector.h"

#define UE_API RENDERASSETS_API

struct FMaterialCacheFieldLeafTreeLeaf
{
	/** Levels below the lattice cell */
	int32 Depth = 0;

	/** Octree cell within the lattice cell at Depth */
	FIntVector Cell = FIntVector::ZeroValue;

	/** Record index */
	int32 Record = 0;
};

UE_API void DecodeMaterialCacheFieldLeafTreeCell(TConstArrayView<FUintVector4> Slots, int32 Cell, TArray<FMaterialCacheFieldLeafTreeLeaf>& OutLeaves);

#undef UE_API
