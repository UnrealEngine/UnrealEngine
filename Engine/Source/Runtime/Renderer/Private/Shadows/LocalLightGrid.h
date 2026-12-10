// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/GenericOctree.h"
#include "Math/Sphere.h"

namespace UE::Shadow
{

/**
 * Local light bounds by light index, binned in a hashed grid of cells for overlap queries.
 * A light whose query box covers more cells than a light is binned in is kept in a list that every query walks.
 */
class FLocalLightGrid
{
public:
	struct FLight
	{
		FSphere Bounds;

		/** Contains the box of Bounds. */
		FBoxCenterAndExtent QueryBounds;

		int32 LightIndex = INDEX_NONE;
	};

	/** Adds the light, or replaces its bounds. QueryBox contains the box of Bounds. */
	void Set(int32 LightIndex, const FSphere& Bounds, const FBox& QueryBox);

	/** No-op when the light is not in the grid. */
	void Remove(int32 LightIndex);

	/** Null when the light is not in the grid. Valid until the next Set or Remove. */
	const FLight* Find(int32 LightIndex) const;

	int32 Num() const
	{
		return Lights.Num();
	}

	/**
	 * Calls Function(Light) once for every light whose query box intersects Box.
	 * A light whose query box touches Box is included even when rounding moved its stored box a little inside.
	 */
	template <typename FunctionType>
	void ForEachOverlapping(const FBoxCenterAndExtent& Box, FunctionType&& Function) const;

	void ApplyWorldOffset(const FVector& Offset);

	SIZE_T GetAllocatedSize() const;

	/** Empty when every light is binned in exactly the cells of its query box; otherwise describes the first inconsistency. */
	FString CheckIntegrity() const;

private:
	/** A light listed in a cell: its query box rounded outward to float, so most lights are rejected without reading Lights. */
	struct FCellLight
	{
		FVector3f Min;
		FVector3f Max;
		int32 LightIndex = INDEX_NONE;
	};

	using FCellLights = TArray<FCellLight, TInlineAllocator<2>>;

	/** An inclusive range of cells. */
	struct FCellRange
	{
		FIntVector Min;
		FIntVector Max;

		int64 Num() const;
	};

	/** Edge length of a cell. */
	static constexpr double CellSize = 4096.0;

	/** A light whose query box overlaps more cells is kept in LargeLights. */
	static constexpr int64 MaxCellsPerLight = 64;

	/** A query box that overlaps more cells walks every light instead of the cells. */
	static constexpr int64 MaxCellsPerQuery = 64;

	/** Added to a query box's extent; covers the rounding of a stored box built from a sphere far from the origin. */
	static constexpr double OverlapSlack = 1.0;

	static FCellRange GetCellRange(const FBoxCenterAndExtent& Box);

	/** The float box contains Box. */
	static void GetFloatBox(const FBoxCenterAndExtent& Box, FVector3f& OutMin, FVector3f& OutMax);

	static FCellLight MakeCellLight(const FLight& Light);

	template <typename FunctionType>
	static void ForEachCell(const FCellRange& Range, FunctionType&& Function);

	/** Lists the light in every cell of Range, or in LargeLights when Range has more cells than a light is binned in. */
	void Bin(const FLight& Light, const FCellRange& Range);

	/** Undoes Bin with the same Range. */
	void Unbin(int32 LightIndex, const FCellRange& Range);

	/** Replaces the light's float box in every cell of Range; Range is the light's binned range. */
	void Rebox(const FLight& Light, const FCellRange& Range);

	/** In no particular order. */
	TArray<FLight> Lights;

	/** By light index: the light's position in Lights, or INDEX_NONE. */
	TArray<int32> Slots;

	/** By cell: the lights whose query box overlaps the cell. */
	TMap<FIntVector, FCellLights> Cells;

	/** Indices of the lights whose query box overlaps too many cells to be binned. */
	TArray<int32> LargeLights;
};

template <typename FunctionType>
void FLocalLightGrid::ForEachCell(const FCellRange& Range, FunctionType&& Function)
{
	for (int32 Z = Range.Min.Z; Z <= Range.Max.Z; ++Z)
	{
		for (int32 Y = Range.Min.Y; Y <= Range.Max.Y; ++Y)
		{
			for (int32 X = Range.Min.X; X <= Range.Max.X; ++X)
			{
				Function(FIntVector(X, Y, Z));
			}
		}
	}
}

template <typename FunctionType>
void FLocalLightGrid::ForEachOverlapping(const FBoxCenterAndExtent& Box, FunctionType&& Function) const
{
	const FBoxCenterAndExtent Padded(FVector(Box.Center), FVector(Box.Extent) + FVector(OverlapSlack));
	const auto Visit = [&Padded, &Function](const FLight& Light)
	{
		if (Intersect(Light.QueryBounds, Padded))
		{
			Function(Light);
		}
	};

	const FCellRange Range = GetCellRange(Padded);
	if (Range.Num() > MaxCellsPerQuery)
	{
		for (const FLight& Light : Lights)
		{
			Visit(Light);
		}

		return;
	}

	for (const int32 LightIndex : LargeLights)
	{
		Visit(Lights[Slots[LightIndex]]);
	}

	FVector3f QueryMin;
	FVector3f QueryMax;
	GetFloatBox(Padded, QueryMin, QueryMax);

	const bool bSingleCell = Range.Min == Range.Max;
	ForEachCell(Range, [this, &Range, bSingleCell, &QueryMin, &QueryMax, &Visit](const FIntVector& Cell)
	{
		const FCellLights* CellLights = Cells.Find(Cell);
		if (!CellLights)
		{
			return;
		}

		for (const FCellLight& CellLight : *CellLights)
		{
			const bool bSeparated = CellLight.Min.X > QueryMax.X || CellLight.Max.X < QueryMin.X || CellLight.Min.Y > QueryMax.Y || CellLight.Max.Y < QueryMin.Y || CellLight.Min.Z > QueryMax.Z || CellLight.Max.Z < QueryMin.Z;
			if (bSeparated)
			{
				continue;
			}

			const FLight& Light = Lights[Slots[CellLight.LightIndex]];
			if (!bSingleCell)
			{
				// A light listed in several cells of the query is visited in the first cell they share.
				const FCellRange LightRange = GetCellRange(Light.QueryBounds);
				const FIntVector FirstShared(FMath::Max(LightRange.Min.X, Range.Min.X), FMath::Max(LightRange.Min.Y, Range.Min.Y), FMath::Max(LightRange.Min.Z, Range.Min.Z));
				if (Cell != FirstShared)
				{
					continue;
				}
			}

			Visit(Light);
		}
	});
}

}
