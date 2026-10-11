// Copyright Epic Games, Inc. All Rights Reserved.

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

#define UE_API ENGINE_API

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

UE_API bool BuildMaterialCacheFieldFootprint(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, FMaterialCacheFieldFootprint& OutFootprint);

UE_API bool QueryMaterialCacheFieldFootprint(const FMaterialCacheFieldData& Field, const FBox& WorldBounds, FBox2f& OutUVRect, bool& bOutCut);

UE_API bool SerializeMaterialCacheFieldFootprint(FArchive& Ar, TSharedPtr<const FMaterialCacheFieldFootprint>& InOutFootprint);

#undef UE_API
