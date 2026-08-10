// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoFreeLine.h"
#include "Geometry/DoodleGeo.h"
#include "Primitives/DoodleFreeLine.h"

namespace UE::Doodle
{

uint32 HashGeometry(const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex)
{
	return HashCombineFast(HashBrushStyle(InFreeLines.GetBrushStyles(), InFreeLineIndex), HashPoints(InFreeLines.GetPoints(InFreeLineIndex)));
}

FGeometrySize GetGeometrySize(const FDoodleFreeLines& InFreeLines, const FGeometryOptions& InOptions)
{
	FGeometrySize Size;

	const TConstArrayView<int32> PointRanges = InFreeLines.GetPointRanges();
	const TConstArrayView<float> BrushSizes = InFreeLines.GetBrushSizes();

	const int32 FreeLineCount = ensure(PointRanges.Num() == BrushSizes.Num())
		? PointRanges.Num()
		: FMath::Min(PointRanges.Num(), BrushSizes.Num());

	const int32 TotalPointCount = InFreeLines.GetAllPoints().Num();

	for (int32 Index = 0; Index < FreeLineCount; ++Index)
	{
		const int32 StartIndex = PointRanges[Index];
		const int32 EndIndex   = PointRanges.IsValidIndex(Index + 1) ? PointRanges[Index + 1] : TotalPointCount;

		Size.Accumulate(GetPolylineGeometrySize(EndIndex - StartIndex,
			{
				.BrushSize = BrushSizes[Index],
			}));
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex, const FGeometryOptions& InOptions)
{
	BuildPolylineGeometry(InBuilder, InFreeLines.GetPoints(InFreeLineIndex),
		{
			.Color = InFreeLines.GetBrushColors()[InFreeLineIndex],
			.BrushSize = InFreeLines.GetBrushSizes()[InFreeLineIndex],
		});
}

} // UE::Doodle
