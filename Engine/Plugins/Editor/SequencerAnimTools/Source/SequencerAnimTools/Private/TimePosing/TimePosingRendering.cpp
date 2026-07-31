// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/TimePosingRendering.h"

#include "TimePosing/TimePosingData.h"
#include "TimePosing/TimePosingTool.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

namespace UE::AIE::TimePosing::Private
{
	/** Width of an anchor bar in local pixels. */
	static constexpr float AnchorBarWidth = 3.0f;

	/** Opacity of the solid mid-range (full-weight) band. */
	static constexpr float FullWeightFillOpacity = 0.75f;

	/** Outer opacity of a falloff gradient (at the falloff edge = 0 weight). */
	static constexpr float FalloffOuterOpacity = 0.0f;

	/** Inner opacity of a falloff gradient (at the full-weight boundary). */
	static constexpr float FalloffInnerOpacity = 0.75f;

	static void DrawAnchorBar(
		const FTimePosingPaintContext& InCtx,
		double LocalX,
		bool bHighlighted,
		int32 LayerId)
	{
		const float HalfWidth = AnchorBarWidth * 0.5f;
		const FVector2D BarSize(AnchorBarWidth, InCtx.Geometry.GetLocalSize().Y);
		const FVector2D BarOffset(LocalX - HalfWidth, 0.0);

		const FLinearColor BarColor = bHighlighted
			? FMath::Lerp(InCtx.FalloffColor, FLinearColor::White, 0.35f).CopyWithNewOpacity(1.0f)
			: InCtx.FalloffColor.CopyWithNewOpacity(0.9f);

		const FGeometry BarGeometry = InCtx.Geometry.MakeChild(BarSize, FSlateLayoutTransform(BarOffset));

		FSlateDrawElement::MakeBox(
			*InCtx.DrawElements,
			LayerId,
			BarGeometry.ToPaintGeometry(),
			FAppStyle::GetBrush(TEXT("WhiteBrush")),
			InCtx.DrawEffects,
			BarColor);
	}

	static void DrawFalloffGradient(
		const FTimePosingPaintContext& InCtx,
		double LeftX,
		double RightX,
		bool bAscending,
		int32 LayerId)
	{
		if (RightX - LeftX <= 0.0)
		{
			return;
		}

		const FVector2D Size(RightX - LeftX, InCtx.Geometry.GetLocalSize().Y);
		const FVector2D Offset(LeftX, 0.0);
		const FGeometry GradientGeometry = InCtx.Geometry.MakeChild(Size, FSlateLayoutTransform(Offset));

		const FLinearColor StartColor = bAscending
			? InCtx.FalloffColor.CopyWithNewOpacity(FalloffOuterOpacity)
			: InCtx.FalloffColor.CopyWithNewOpacity(FalloffInnerOpacity);
		const FLinearColor EndColor = bAscending
			? InCtx.FalloffColor.CopyWithNewOpacity(FalloffInnerOpacity)
			: InCtx.FalloffColor.CopyWithNewOpacity(FalloffOuterOpacity);

		TArray<FSlateGradientStop> Stops;
		Stops.Add(FSlateGradientStop(FVector2D(0.0, 0.0), StartColor));
		Stops.Add(FSlateGradientStop(Size, EndColor));

		FSlateDrawElement::MakeGradient(
			*InCtx.DrawElements,
			LayerId,
			GradientGeometry.ToPaintGeometry(),
			MoveTemp(Stops),
			EOrientation::Orient_Vertical,
			InCtx.DrawEffects);
	}

	static void DrawFullWeightFill(
		const FTimePosingPaintContext& InCtx,
		double LeftX,
		double RightX,
		int32 LayerId)
	{
		if (RightX - LeftX <= 0.0)
		{
			return;
		}

		const FVector2D Size(RightX - LeftX, InCtx.Geometry.GetLocalSize().Y);
		const FVector2D Offset(LeftX, 0.0);
		const FGeometry FillGeometry = InCtx.Geometry.MakeChild(Size, FSlateLayoutTransform(Offset));

		FSlateDrawElement::MakeBox(
			*InCtx.DrawElements,
			LayerId,
			FillGeometry.ToPaintGeometry(),
			FAppStyle::GetBrush(TEXT("WhiteBrush")),
			InCtx.DrawEffects,
			InCtx.CenterColor.CopyWithNewOpacity(FullWeightFillOpacity));
	}
}

namespace UE::AIE::TimePosing
{
	int32 PaintTool(const FTimePosingPaintContext& InCtx, const UTimePosingData& InData, const FTimePosingTool* InOptionalTool)
	{
		using namespace UE::AIE::TimePosing::Private;

		if (InCtx.DrawElements == nullptr || !InCtx.FrameToLocalPixelX)
		{
			return InCtx.LayerId;
		}

		const double FarLeftX     = InCtx.FrameToLocalPixelX(InData.FarLeft);
		const double MiddleLeftX  = InCtx.FrameToLocalPixelX(InData.MiddleLeft);
		const double MiddleRightX = InCtx.FrameToLocalPixelX(InData.MiddleRight);
		const double FarRightX    = InCtx.FrameToLocalPixelX(InData.FarRight);

		const int32 FillLayer  = InCtx.LayerId;
		const int32 AnchorLayer = InCtx.LayerId + 1;

		DrawFalloffGradient(InCtx, FarLeftX,     MiddleLeftX,  /*bAscending=*/true,  FillLayer);
		DrawFullWeightFill(InCtx, MiddleLeftX,   MiddleRightX, FillLayer);
		DrawFalloffGradient(InCtx, MiddleRightX, FarRightX,    /*bAscending=*/false, FillLayer);

		const TOptional<EAnchor> Dragging = InOptionalTool ? InOptionalTool->GetDraggingAnchor() : TOptional<EAnchor>();

		DrawAnchorBar(InCtx, FarLeftX,     Dragging == EAnchor::FarLeft,     AnchorLayer);
		DrawAnchorBar(InCtx, MiddleLeftX,  Dragging == EAnchor::MiddleLeft,  AnchorLayer);
		DrawAnchorBar(InCtx, MiddleRightX, Dragging == EAnchor::MiddleRight, AnchorLayer);
		DrawAnchorBar(InCtx, FarRightX,    Dragging == EAnchor::FarRight,    AnchorLayer);

		return AnchorLayer + 1;
	}
}
