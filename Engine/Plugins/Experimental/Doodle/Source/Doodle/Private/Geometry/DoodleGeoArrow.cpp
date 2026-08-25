// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoArrow.h"
#include "Geometry/DoodleGeo.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/EnumerateRange.h"
#include "Primitives/DoodleArrow.h"

namespace UE::Doodle
{

uint32 HashGeometry(const FDoodleArrows& InArrows, int32 InArrowIndex)
{
	uint32 Hash = HashBrushStyle(InArrows.GetBrushStyles(), InArrowIndex);
	Hash = HashCombineFast(Hash, HashPoints(InArrows.GetPoints(InArrowIndex)));
	Hash = HashCombineFast(Hash, GetTypeHash(static_cast<uint8>(InArrows.GetProperties()[InArrowIndex])));
	return Hash;
}

FGeometrySize GetGeometrySize(const FDoodleArrows& InArrows, const FGeometryOptions& InOptions)
{
	FGeometrySize Size;

	const TConstArrayView<EDoodleArrowProperties> AllProperties = InArrows.GetProperties();

	for (TConstEnumerateRef<float> BrushSize : EnumerateRange(InArrows.GetBrushSizes()))
	{
		// BuildGeometry earlies out for brush sizes of zero or less
		if (*BrushSize <= 0.f)
		{
			continue;
		}

		const TConstArrayView<FVector2f> Points = InArrows.GetPoints(BrushSize.GetIndex());
		if (Points.Num() != 2)
		{
			continue;
		}

		// BuildGeometry earlies out when end and start are the same
		if (Points[0].Equals(Points[1]))
		{
			continue;
		}

		const bool bBidirectional = EnumHasAnyFlags(AllProperties[BrushSize.GetIndex()], EDoodleArrowProperties::Bidirectional);
		const int32 ArrowHeadCount = bBidirectional ? 2 : 1;

		// Quad for the body
		Size.VertexCount += 4;
		Size.TriangleCount += 2;

		// A triangle for each arrowhead
		Size.VertexCount += ArrowHeadCount * 3;
		Size.TriangleCount += ArrowHeadCount;

		// A round cap is added to the tail (tail only exists for unidirectional arrows)
		if (!bBidirectional)
		{
			const FGeometrySize CapGeometrySize = GetRoundCapGeometrySize(*BrushSize * 0.5f);
			Size.VertexCount   += CapGeometrySize.VertexCount;
			Size.TriangleCount += CapGeometrySize.TriangleCount;
		}
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleArrows& InArrows, int32 InArrowIndex, const FGeometryOptions& InOptions)
{
	const TConstArrayView<FVector2f> Points = InArrows.GetPoints(InArrowIndex);
	const float BrushSize = InArrows.GetBrushSizes()[InArrowIndex];

	if (BrushSize <= 0.f || Points.Num() != 2)
	{
		return;
	}

	const FVector2f Start = Points[0];
	const FVector2f End   = Points[1];

	if (Start.Equals(End))
	{
		return;
	}

	// Arrowhead dimensions relative to the brush size.
	// TODO: These are rough numbers that might need tweaking
	constexpr float ArrowHeadLengthScale    = 3.f;
	constexpr float ArrowHeadWidthScale     = 3.f;
	const EDoodleArrowProperties Properties = InArrows.GetProperties()[InArrowIndex];
	const bool bBidirectional               = EnumHasAnyFlags(Properties, EDoodleArrowProperties::Bidirectional);
	const FLinearColor BrushColor           = InArrows.GetBrushColors()[InArrowIndex];

	const FVector2f Direction = (End - Start).GetSafeNormal();
	const FVector2f Normal    = FVector2f(-Direction.Y, Direction.X);
	const float BrushHalfSize = BrushSize * 0.5f;
	const float HeadHalfWidth = BrushSize * ArrowHeadWidthScale * 0.5f;
	const float ArrowLength   = (End - Start).Size();
	const float MaxHeadLength = bBidirectional ? ArrowLength * 0.5f : ArrowLength;
	const float HeadLength    = FMath::Min(BrushSize * ArrowHeadLengthScale, MaxHeadLength);

	// The body stops at the base of each arrowhead to avoid overdraw
	const FVector2f BodyStart = bBidirectional ? Start + Direction * HeadLength : Start;
	const FVector2f BodyEnd = End - Direction * HeadLength;

	// Arrow body quad
	const FVector2f BodyHalfDisplacement = Normal * BrushHalfSize;
	const int32 TL = InBuilder.AddVertex(BodyStart + BodyHalfDisplacement, BrushColor); // Top Left
	const int32 BL = InBuilder.AddVertex(BodyStart - BodyHalfDisplacement, BrushColor); // Bottom Left
	const int32 TR = InBuilder.AddVertex(BodyEnd   + BodyHalfDisplacement, BrushColor); // Top Right
	const int32 BR = InBuilder.AddVertex(BodyEnd   - BodyHalfDisplacement, BrushColor); // Bottom Right

	InBuilder.AddTriangle(TL, TR, BR);
	InBuilder.AddTriangle(TL, BR, BL);

	auto BuildArrowHead =
		[&InBuilder, HeadLength, HeadHalfWidth, BrushColor](FVector2f InTip, FVector2f InDirection)
		{
			const FVector2f HeadNormal = FVector2f(-InDirection.Y, InDirection.X);
			const FVector2f Base = InTip - InDirection * HeadLength;

			const int32 Tip   = InBuilder.AddVertex(InTip, BrushColor);
			const int32 Left  = InBuilder.AddVertex(Base + HeadNormal * HeadHalfWidth, BrushColor);
			const int32 Right = InBuilder.AddVertex(Base - HeadNormal * HeadHalfWidth, BrushColor);

			InBuilder.AddTriangle(Tip, Left, Right);
		};

	BuildArrowHead(End, Direction);

	if (bBidirectional)
	{
		BuildArrowHead(Start, -Direction);
	}
	else
	{
		BuildRoundCapGeometry(InBuilder, BodyStart, -Direction, BrushHalfSize, BrushColor);
	}
}

} // UE::Doodle
