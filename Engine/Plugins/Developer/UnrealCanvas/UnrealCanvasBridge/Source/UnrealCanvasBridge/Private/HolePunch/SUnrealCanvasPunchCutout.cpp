// Copyright Epic Games, Inc. All Rights Reserved.

#include "HolePunch/SUnrealCanvasPunchCutout.h"

#include "Layout/Clipping.h"
#include "Rendering/DrawElements.h"

void SUnrealCanvasPunchCutout::Construct(const FArguments& InArgs)
{
	Covers = InArgs._Covers;
	ChildSlot
	[
		InArgs._Content.Widget
	];
}

int32 SUnrealCanvasPunchCutout::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const TArray<FBox2f> Fractions = Covers.Get();
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	if (Fractions.IsEmpty() || Size.X <= 0.0f || Size.Y <= 0.0f)
	{
		return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	}

	TArray<FBox2f> LocalCovers;
	LocalCovers.Reserve(Fractions.Num());
	for (const FBox2f& Cover : Fractions)
	{
		LocalCovers.Emplace(Cover.Min * Size, Cover.Max * Size);
	}
	int32 MaxLayer = LayerId;
	for (const FBox2f& Part : Uncovered(FBox2f(FVector2f::ZeroVector, Size), LocalCovers))
	{
		OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(Part.GetSize(), FSlateLayoutTransform(Part.Min))));
		MaxLayer = FMath::Max(MaxLayer,
			SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled));
		OutDrawElements.PopClip();
	}
	return MaxLayer;
}

TArray<FBox2f> SUnrealCanvasPunchCutout::Uncovered(const FBox2f& Bounds, TConstArrayView<FBox2f> InCovers)
{
	auto AddIfThick = [](TArray<FBox2f>& Parts, const FVector2f& Min, const FVector2f& Max)
	{
		constexpr float MinThickness = 0.5f;
		if (Max.X - Min.X >= MinThickness && Max.Y - Min.Y >= MinThickness)
		{
			Parts.Emplace(Min, Max);
		}
	};

	TArray<FBox2f> Parts;
	AddIfThick(Parts, Bounds.Min, Bounds.Max);
	for (const FBox2f& Cover : InCovers)
	{
		TArray<FBox2f> Next;
		for (const FBox2f& Part : Parts)
		{
			const float Left = FMath::Max(Part.Min.X, Cover.Min.X);
			const float Right = FMath::Min(Part.Max.X, Cover.Max.X);
			const float Top = FMath::Max(Part.Min.Y, Cover.Min.Y);
			const float Bottom = FMath::Min(Part.Max.Y, Cover.Max.Y);
			if (Right <= Left || Bottom <= Top)
			{
				Next.Add(Part);
				continue;
			}
			// Above and below the cover across the part's width, then left and right of it in between.
			AddIfThick(Next, Part.Min, FVector2f(Part.Max.X, Top));
			AddIfThick(Next, FVector2f(Part.Min.X, Bottom), Part.Max);
			AddIfThick(Next, FVector2f(Part.Min.X, Top), FVector2f(Left, Bottom));
			AddIfThick(Next, FVector2f(Right, Top), FVector2f(Part.Max.X, Bottom));
		}
		Parts = MoveTemp(Next);
	}
	return Parts;
}
