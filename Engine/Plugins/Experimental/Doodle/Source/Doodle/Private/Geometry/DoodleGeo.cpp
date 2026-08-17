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

int32 GetSemiCircleSegmentCount(float InRadius)
{
	// TODO: These are rough numbers that might need tweaking
	return FMath::Clamp(FMath::CeilToInt(InRadius * 0.25f), 8, 32);
}

FGeometrySize GetRoundCapGeometrySize(float InRadius)
{
	if (InRadius <= 0.f)
	{
		return FGeometrySize();
	}

	const int32 SegmentCount = GetSemiCircleSegmentCount(InRadius);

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
	const int32 SegmentCount  = GetSemiCircleSegmentCount(InRadius);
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

FLinearColor GetFillColor(const FLinearColor& InBorderColor, float InAlpha)
{
	return FLinearColor(InBorderColor.R, InBorderColor.G, InBorderColor.B, InAlpha);
}

} // UE::Doodle
