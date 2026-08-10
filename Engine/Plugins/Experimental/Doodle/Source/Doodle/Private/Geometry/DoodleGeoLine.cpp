// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeoLine.h"
#include "Geometry/DoodleGeo.h"
#include "Misc/Zip.h"
#include "Primitives/DoodleLine.h"

namespace UE::Doodle
{

uint32 HashGeometry(const FDoodleLines& InLines, int32 InLineIndex)
{
	uint32 Hash = HashBrushStyle(InLines.GetBrushStyles(), InLineIndex);
	Hash = HashCombineFast(Hash, GetTypeHash(InLines.GetStarts()[InLineIndex]));
	Hash = HashCombineFast(Hash, GetTypeHash(InLines.GetEnds()[InLineIndex]));
	return Hash;
}

FGeometrySize GetGeometrySize(const FDoodleLines& InLines, const FGeometryOptions& InOptions)
{
	FGeometrySize Size;

	for (const auto& [Start, End, BrushSize] : UE::Zip(InLines.GetStarts(), InLines.GetEnds(), InLines.GetBrushSizes()))
	{
		// BuildGeometry earlies out when end and start are the same
		if (BrushSize <= 0.f || Start.Equals(End))
		{
			continue;
		}

		Size.VertexCount   += 4; // 4 vertices for the body quad
		Size.TriangleCount += 2; // 2 triangles for the body quad

		const FGeometrySize CapGeometrySize = GetRoundCapGeometrySize(BrushSize * 0.5f);
		Size.VertexCount   += CapGeometrySize.VertexCount * 2;
		Size.TriangleCount += CapGeometrySize.TriangleCount * 2;
	}

	return Size;
}

void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleLines& InLines, int32 InLineIndex, const FGeometryOptions& InOptions)
{
	const FVector2f Start = InLines.GetStarts()[InLineIndex];
	const FVector2f End   = InLines.GetEnds()[InLineIndex];
	const float BrushSize = InLines.GetBrushSizes()[InLineIndex];

	if (BrushSize <= 0.f || Start.Equals(End))
	{
		return;
	}

	const FLinearColor BrushColor        = InLines.GetBrushColors()[InLineIndex];
	const FVector2f LineDirection        = (End - Start).GetSafeNormal();
	const FVector2f LineNormal           = FVector2f(-LineDirection.Y, LineDirection.X);
	const float BrushHalfSize            = BrushSize * 0.5f;
	const FVector2f BodyHalfDisplacement = LineNormal * BrushHalfSize;

	const int32 TL = InBuilder.AddVertex(Start + BodyHalfDisplacement, BrushColor); // Top Left
	const int32 BL = InBuilder.AddVertex(Start - BodyHalfDisplacement, BrushColor); // Bottom Left
	const int32 TR = InBuilder.AddVertex(End   + BodyHalfDisplacement, BrushColor); // Top Right
	const int32 BR = InBuilder.AddVertex(End   - BodyHalfDisplacement, BrushColor); // Bottom Right

	InBuilder.AddTriangle(TL, TR, BR);
	InBuilder.AddTriangle(TL, BR, BL);

	BuildRoundCapGeometry(InBuilder, Start, -LineDirection, BrushHalfSize, BrushColor);
	BuildRoundCapGeometry(InBuilder, End  ,  LineDirection, BrushHalfSize, BrushColor);
}

} // UE::Doodle
