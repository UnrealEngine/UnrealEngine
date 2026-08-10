// Copyright Epic Games, Inc. All Rights Reserved.

#include "Geometry/DoodleGeo.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "Primitives/DoodleBrushStyle.h"
#include "Templates/TypeHash.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Gets the number of segments used to approximate a round cap's semicircle. */
int32 GetRoundCapSegmentCount(float InRadius)
{
	// TODO: These are rough numbers that might need tweaking
	return FMath::Clamp(FMath::CeilToInt(InRadius * 0.25f), 8, 32);
}

/**
 * Computes the normal of a point by using the direction coming into and out of the point and calculating a tangent for it.
 * This tangent is then rotated to get the normal
 */
FVector2f ComputePolylinePointNormal(TConstArrayView<FVector2f> InPoints, int32 InIndex)
{
	const FVector2f DirectionIn = InPoints.IsValidIndex(InIndex - 1)
		? (InPoints[InIndex] - InPoints[InIndex - 1]).GetSafeNormal()
		: FVector2f::ZeroVector;

	const FVector2f DirectionOut = InPoints.IsValidIndex(InIndex + 1)
		? (InPoints[InIndex + 1] - InPoints[InIndex]).GetSafeNormal()
		: FVector2f::ZeroVector;

	FVector2f Tangent = (DirectionIn + DirectionOut).GetSafeNormal();
	if (Tangent.IsNearlyZero())
	{
		// Two directions cancel out, fallback to direction out for now.
		// TODO
		Tangent = DirectionOut;
	}
	return FVector2f(-Tangent.Y, Tangent.X);
}

} // Anonymous namespace
} // Private

bool FGeometryOptions::Equals(const FGeometryOptions& InOther) const
{
	return bPreview == InOther.bPreview;
}

FViewTransform MakeGeometryTransform(const FViewTransform& InViewTransform)
{
	const float ScalarScale = InViewTransform.GetScalarScale();
	return FViewTransform(FViewTransform::FDirectArguments
		{
			.ViewBox = InViewTransform.GetViewBox(),
			.VectorScale = FMath::IsNearlyZero(ScalarScale) ? FVector2f::ZeroVector : InViewTransform.GetVectorScale() / ScalarScale,
			.ScalarScale = 1.f,
		});
}

uint32 HashPoints(TConstArrayView<FVector2f> InPoints)
{
	uint32 Hash = GetTypeHash(InPoints.Num());
	for (const FVector2f& Point : InPoints)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Point));
	}
	return Hash;
}

uint32 HashBrushStyle(const FDoodleBrushStyles& InBrushStyles, int32 InIndex)
{
	return HashCombineFast(GetTypeHash(InBrushStyles.GetBrushSizes()[InIndex]), GetTypeHash(InBrushStyles.GetBrushColors()[InIndex]));
}

void FGeometrySize::Accumulate(const FGeometrySize& InOther)
{
	VertexCount += InOther.VertexCount;
	TriangleCount += InOther.TriangleCount;
	Bound = FMath::Min(Bound, InOther.Bound); // Bound enum ordered from weakest to strongest
}

FGeometrySize GetRoundCapGeometrySize(float InRadius)
{
	if (InRadius <= 0.f)
	{
		return FGeometrySize();
	}

	const int32 SegmentCount = Private::GetRoundCapSegmentCount(InRadius);

	FGeometrySize Size;
	Size.VertexCount   = SegmentCount + 2; // semicircle center vertex + (SegmentCount + 1) arc vertices
	Size.TriangleCount = SegmentCount; // one triangle per arc segment
	return Size;
}

void BuildRoundCapGeometry(const FGeometryBuilder& InBuilder, FVector2f InCenter, FVector2f InDirection, float InRadius, FLinearColor InColor)
{
	InDirection = InDirection.GetSafeNormal();
	if (InRadius <= 0.f || InDirection.IsNearlyZero())
	{
		return;
	}

	const FVector2f Normal    = FVector2f(-InDirection.Y, InDirection.X);
	const int32 SegmentCount  = Private::GetRoundCapSegmentCount(InRadius);
	const float AngleStep     = UE_PI / SegmentCount;

	// An arc triangle is composed of the center vertex and two neighboring vertices in the arc.
	const int32 CenterVertex  = InBuilder.AddVertex(InCenter, InColor);

	// First arc vertex on angle 0 (i.e. perpendicular of the direction * radius)
	int32 PreviousVertexIndex = InBuilder.AddVertex(InCenter + Normal * InRadius, InColor);

	for (int32 SegmentIndex = 1; SegmentIndex <= SegmentCount; ++SegmentIndex)
	{
		const float Angle = SegmentIndex * AngleStep;
		const FVector2f ArcVertex = InCenter + (FMath::Cos(Angle) * Normal + FMath::Sin(Angle) * InDirection) * InRadius;
		const int32 VertexIndex = InBuilder.AddVertex(ArcVertex, InColor);

		InBuilder.AddTriangle(CenterVertex, PreviousVertexIndex, VertexIndex);

		PreviousVertexIndex = VertexIndex;
	}
}

FGeometrySize GetPolylineGeometrySize(int32 InPointCount, const FPolylineStyle& InStyle)
{
	if (InPointCount <= 0 || InStyle.BrushSize <= 0.f)
	{
		return FGeometrySize();
	}

	FGeometrySize Size;

	const FGeometrySize CapSize = GetRoundCapGeometrySize(InStyle.BrushSize * 0.5f);
	Size.VertexCount += CapSize.VertexCount * 2;
	Size.TriangleCount += CapSize.TriangleCount * 2;

	if (InPointCount > 1)
	{
		Size.VertexCount += InPointCount * 2; // 2 vertices per segment slice.
		Size.TriangleCount += 2 * (InPointCount - 1); // a quad per segment
	}

	return Size;
}

void BuildPolylineGeometry(const FGeometryBuilder& InBuilder, TConstArrayView<FVector2f> InPoints, const FPolylineStyle& InStyle)
{
	if (InPoints.IsEmpty() || InStyle.BrushSize <= 0.f)
	{
		return;
	}

	const float BrushHalfSize = InStyle.BrushSize * 0.5f;

	// Single point is just two round caps joined together.
	if (InPoints.Num() == 1)
	{
		const FVector2f CapDirection = FVector2f(1.f, 0.f);
		BuildRoundCapGeometry(InBuilder, InPoints[0], CapDirection, BrushHalfSize, InStyle.Color);
		BuildRoundCapGeometry(InBuilder, InPoints[0], -CapDirection, BrushHalfSize, InStyle.Color);
		return;
	}

	// Keeps track of the first vertex index that got added to treat that as the relative index 0.
	int32 VertexOffset = INDEX_NONE;

	for (int32 PointIndex = 0; PointIndex < InPoints.Num(); ++PointIndex)
	{
		const FVector2f Point = InPoints[PointIndex];
		const FVector2f Normal = Private::ComputePolylinePointNormal(InPoints, PointIndex);

		const int32 TopVertexIndex = InBuilder.AddVertex(Point + Normal * BrushHalfSize, InStyle.Color); // "Top" vertex
		InBuilder.AddVertex(Point - Normal * BrushHalfSize, InStyle.Color); // "Bottom" vertex

		if (VertexOffset == INDEX_NONE)
		{
			VertexOffset = TopVertexIndex;
		}
	}

	for (int32 PointIndex = 0; PointIndex < InPoints.Num() - 1; ++PointIndex)
	{
		const int32 CurrTopVertex = VertexOffset + 2 * PointIndex;
		const int32 CurrBotVertex = CurrTopVertex + 1;
		const int32 NextTopVertex = VertexOffset + 2 * (PointIndex + 1);
		const int32 NextBotVertex = NextTopVertex + 1;

		InBuilder.AddTriangle(CurrTopVertex, NextTopVertex, NextBotVertex);
		InBuilder.AddTriangle(CurrTopVertex, NextBotVertex, CurrBotVertex);
	}

	// Add round cap on each end
	const int32 LastIndex = InPoints.Num() - 1;
	BuildRoundCapGeometry(InBuilder, InPoints[0], InPoints[0] - InPoints[1], BrushHalfSize, InStyle.Color);
	BuildRoundCapGeometry(InBuilder, InPoints[LastIndex], InPoints[LastIndex] - InPoints[LastIndex - 1], BrushHalfSize, InStyle.Color);
}

FLinearColor GetFillColor(const FLinearColor& InBorderColor, float InAlpha)
{
	return FLinearColor(InBorderColor.R, InBorderColor.G, InBorderColor.B, InAlpha);
}

} // UE::Doodle
