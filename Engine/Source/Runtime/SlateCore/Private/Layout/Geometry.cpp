// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Layout/Geometry.h"
#include "Layout/SlateRotatedRect.h"
#include "Layout/PaintGeometry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Geometry)

FGeometry::FGeometry() 
	: Size(0.0f, 0.0f)
	, Scale(1.0f)
	, AbsolutePosition(0.0f, 0.0f)
	, bHasRenderTransform(false)
{
}

FGeometry& FGeometry::operator=(const FGeometry& RHS)
{
	// HACK to allow us to make FGeometry public members immutable to catch misuse.
	if (this != &RHS)
	{
		FMemory::Memcpy(*this, RHS);
	}
	return *this;
}

FString FGeometry::ToString() const
{
	return FString::Printf(TEXT("[Abs=%s, Scale=%.2f, Size=%s]"), *AbsolutePosition.ToString(), Scale, *FVector2f(Size).ToString());
}

FPaintGeometry FGeometry::ToPaintGeometry() const
{
	return FPaintGeometry(GetAccumulatedLayoutTransform(), GetAccumulatedRenderTransform(), FVector2f(Size), bHasRenderTransform);
}

FPaintGeometry FGeometry::ToPaintGeometry(const FVector2f& InLocalSize, const FSlateLayoutTransform& InLayoutTransform) const
{
	FSlateLayoutTransform NewAccumulatedLayoutTransform = Concatenate(InLayoutTransform, GetAccumulatedLayoutTransform());
	return FPaintGeometry(NewAccumulatedLayoutTransform, Concatenate(InLayoutTransform, GetAccumulatedRenderTransform()), UE::Slate::CastToVector2f(InLocalSize), bHasRenderTransform);
}

FPaintGeometry FGeometry::ToPaintGeometry(const FVector2f& InLocalSize, const FSlateLayoutTransform& InLayoutTransform, const FSlateRenderTransform& RenderTransform, const FVector2f& RenderTransformPivot) const
{
	return MakeChild(InLocalSize, InLayoutTransform, RenderTransform, RenderTransformPivot).ToPaintGeometry();
}

FPaintGeometry FGeometry::ToPaintGeometry(const FSlateLayoutTransform& LayoutTransform) const
{
	return ToPaintGeometry(FVector2f(Size), LayoutTransform);
}

FPaintGeometry FGeometry::ToOffsetPaintGeometry(const FVector2f& LocalOffset) const
{
	return ToPaintGeometry(FSlateLayoutTransform(UE::Slate::CastToVector2f(LocalOffset)));
}

FPaintGeometry FGeometry::ToInflatedPaintGeometry(const FVector2f& InflateAmount) const
{
	FVector2f InflateAmount2f = UE::Slate::CastToVector2f(InflateAmount);
	// This essentially adds (or subtracts) a border around the widget. We scale the size then offset by the border amount.
	// Note this is not scaling child widgets, so the scale is not changing.
	FVector2f NewSize = FVector2f(Size) + InflateAmount2f* 2;
	return ToPaintGeometry(NewSize, FSlateLayoutTransform(-InflateAmount2f));
}

FSlateRect FGeometry::GetLayoutBoundingRect(const FSlateRect& LocalSpaceRect) const
{
	return TransformRect(GetAccumulatedLayoutTransform(), FSlateRotatedRect(LocalSpaceRect)).ToBoundingRect();
}

FSlateRect FGeometry::GetRenderBoundingRect(const FSlateRect& LocalSpaceRect) const
{
	return TransformRect(GetAccumulatedRenderTransform(), FSlateRotatedRect(LocalSpaceRect)).ToBoundingRect();
}

bool FGeometry::IsUnderLocation(const FVector2f& AbsoluteCoordinate) const
{
	// this render transform invert is a little expensive. We might consider caching it?
	FSlateRotatedRect Rect = TransformRect(GetAccumulatedRenderTransform(), FSlateRotatedRect(FSlateRect(FVector2f(0.0f, 0.0f), FVector2f(Size))));
	return Rect.IsUnderLocation(AbsoluteCoordinate);
}
