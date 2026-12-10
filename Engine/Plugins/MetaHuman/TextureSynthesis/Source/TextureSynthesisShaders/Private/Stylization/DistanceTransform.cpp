// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DistanceTransform.h"

namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
/** A squared distance that no finite texel can reach; marks "no feature on this line". */
constexpr int64 Infinite = TNumericLimits<int64>::Max() / 4;

/** A rational boundary between two parabolas of the lower envelope; Den > 0. Den 0 encodes minus infinity (Num < 0) or plus infinity (Num > 0). */
struct FBoundary
{
	int64 Num = 0;
	int64 Den = 0;
};

/** Boundary <= Other. */
bool LessOrEqual(const FBoundary& Boundary, const FBoundary& Other)
{
	if (Boundary.Den == 0)
	{
		return Boundary.Num < 0 || (Other.Den == 0 && Other.Num > 0);
	}
	if (Other.Den == 0)
	{
		return Other.Num > 0;
	}
	return Boundary.Num * Other.Den <= Other.Num * Boundary.Den;
}

/** Boundary < Position. */
bool LessThan(const FBoundary& Boundary, int64 Position)
{
	if (Boundary.Den == 0)
	{
		return Boundary.Num < 0;
	}
	return Boundary.Num < Position * Boundary.Den;
}

/**
 * One line of the transform: Values holds, per position, a finite squared distance or Infinite. OutDistance gets the
 * lower envelope min over q of (p - q)^2 + Values[q]. Scratch arrays are reused between lines.
 */
void TransformLine(TConstArrayView<int64> Values, TArrayView<int64> OutDistance, TArray<int32>& Vertices, TArray<FBoundary>& Boundaries)
{
	const int32 Count = Values.Num();
	Vertices.SetNumUninitialized(Count, EAllowShrinking::No);
	Boundaries.SetNumUninitialized(Count + 1, EAllowShrinking::No);
	int32 Last = -1;
	for (int32 Position = 0; Position < Count; ++Position)
	{
		if (Values[Position] >= Infinite)
		{
			continue;
		}
		if (Last < 0)
		{
			Last = 0;
			Vertices[0] = Position;
			Boundaries[0] = {-1, 0};
			Boundaries[1] = {1, 0};
			continue;
		}
		FBoundary Intersection;
		for (;;)
		{
			const int64 Vertex = Vertices[Last];
			const int64 Q = Position;
			Intersection.Num = (Values[Position] + Q * Q) - (Values[Vertex] + Vertex * Vertex);
			Intersection.Den = 2 * (Q - Vertex);
			if (LessOrEqual(Intersection, Boundaries[Last]))
			{
				--Last;
				continue;
			}
			break;
		}
		++Last;
		Vertices[Last] = Position;
		Boundaries[Last] = Intersection;
		Boundaries[Last + 1] = {1, 0};
	}
	if (Last < 0)
	{
		for (int32 Position = 0; Position < Count; ++Position)
		{
			OutDistance[Position] = Infinite;
		}
		return;
	}
	int32 Segment = 0;
	for (int32 Position = 0; Position < Count; ++Position)
	{
		while (LessThan(Boundaries[Segment + 1], Position))
		{
			++Segment;
		}
		const int64 Offset = Position - Vertices[Segment];
		OutDistance[Position] = Offset * Offset + Values[Vertices[Segment]];
	}
}
}

void ExactDistanceTransform(TConstArrayView<uint8> Mask, FIntPoint Size, TArray<double>& OutDistance)
{
	using namespace Private;
	const int32 Width = Size.X;
	const int32 Height = Size.Y;
	check(Mask.Num() == Width * Height);
	TArray<int64> Column;
	TArray<int64> ColumnResult;
	TArray<int64> Squared;
	TArray<int32> Vertices;
	TArray<FBoundary> Boundaries;
	Column.SetNumUninitialized(Height);
	ColumnResult.SetNumUninitialized(Height);
	Squared.SetNumUninitialized(Width * Height);
	// Pass 1 along every column: squared distance to the nearest zero texel of the same column.
	for (int32 X = 0; X < Width; ++X)
	{
		for (int32 Y = 0; Y < Height; ++Y)
		{
			Column[Y] = Mask[Y * Width + X] == 0 ? 0 : Infinite;
		}
		TransformLine(Column, ColumnResult, Vertices, Boundaries);
		for (int32 Y = 0; Y < Height; ++Y)
		{
			Squared[Y * Width + X] = ColumnResult[Y];
		}
	}
	// Pass 2 along every row: the envelope over the column results gives the exact 2D squared distance.
	TArray<int64> RowResult;
	RowResult.SetNumUninitialized(Width);
	OutDistance.SetNumUninitialized(Width * Height);
	for (int32 Y = 0; Y < Height; ++Y)
	{
		TransformLine(TConstArrayView<int64>(Squared.GetData() + Y * Width, Width), RowResult, Vertices, Boundaries);
		for (int32 X = 0; X < Width; ++X)
		{
			const int64 Value = RowResult[X];
			OutDistance[Y * Width + X] = Value >= Infinite ? TNumericLimits<double>::Max() : FMath::Sqrt(static_cast<double>(Value));
		}
	}
}
}
