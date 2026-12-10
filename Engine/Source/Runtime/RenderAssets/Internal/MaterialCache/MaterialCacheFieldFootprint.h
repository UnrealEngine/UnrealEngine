// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/IntVector.h"
#include "Templates/SharedPointer.h"

class FArchive;
struct FMaterialCacheFieldBlobView;
struct FMaterialCacheFieldDesc;
struct FMaterialCacheFieldData;

#define UE_API RENDERASSETS_API

struct FMaterialCacheFieldFootprintNode
{
	/** Quantized UV min, u in the low half */
	uint32 PackedMin = 0;

	/** Quantized UV max, u in the low half */
	uint32 PackedMax = 0;

	/** First child index, child mask and cut bit */
	uint32 PackedChildren = 0;
};

struct FMaterialCacheFieldFootprint
{
	/** Leaf grid splits per axis */
	FIntVector LeafSplits = FIntVector::ZeroValue;

	/** Nodes in breadth first order, root first */
	TArray<FMaterialCacheFieldFootprintNode> Nodes;
};

struct FMaterialCacheFieldFootprintRegion
{
	/** Conservative UV bounds of the region */
	FBox2f UVRect = FBox2f(ForceInit);

	/** Region touches a cut cell */
	bool bCut = false;
};

bool QueryMaterialCacheFieldFootprint(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, FBox2f& OutUVRect, bool& bOutCut);

UE_API bool QueryMaterialCacheFieldFootprintRegions(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, bool bSplitRegions, TArray<FMaterialCacheFieldFootprintRegion>& OutRegions);

UE_API bool QueryMaterialCacheFieldFootprintLeaves(const FMaterialCacheFieldData& Field, const FVector2f& UV, TArray<FBox>& OutWorldBoxes);

bool SerializeMaterialCacheFieldFootprint(FArchive& Ar, TSharedPtr<const FMaterialCacheFieldFootprint>& InOutFootprint);

#undef UE_API
