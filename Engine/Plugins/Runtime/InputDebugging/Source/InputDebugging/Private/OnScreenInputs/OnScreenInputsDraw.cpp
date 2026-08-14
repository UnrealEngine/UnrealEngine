// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnScreenInputsDraw.h"

#if !UE_BUILD_SHIPPING

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/SlateTypes.h"

namespace OnScreenInputsDraw
{

void CircleOutline(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	const FVector2f& PixelCenter, const float PixelRadius,
	const FLinearColor& Color, const float Thickness, const int32 Segments)
{
	const int32 SegmentCount = (Segments < 3) ? 3 : Segments;

	TArray<FVector2f> Points;
	Points.Reserve(SegmentCount + 1);
	for (int32 i = 0; i <= SegmentCount; ++i)
	{
		const float Theta = (static_cast<float>(i) / SegmentCount) * (2.f * UE_PI);
		Points.Add(FVector2f(
			PixelCenter.X + FMath::Cos(Theta) * PixelRadius,
			PixelCenter.Y + FMath::Sin(Theta) * PixelRadius));
	}

	FSlateDrawElement::MakeLines(
		OutDrawElements, LayerId, Geo.ToPaintGeometry(),
		MoveTemp(Points), ESlateDrawEffect::None, Color, /*bAntialias=*/ true, Thickness);
}

void FilledCircle(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	FBrushScratch& Scratch, const FVector2f& PixelCenter, const float PixelRadius,
	const FLinearColor& Color)
{
	// Pool self-guards — no HasSpace() check needed at call sites.
	FSlateBrush& Brush = Scratch.AddRoundedBrush(PixelRadius);
	const FVector2f Size(PixelRadius * 2.f, PixelRadius * 2.f);
	const FVector2f TopLeft(PixelCenter.X - PixelRadius, PixelCenter.Y - PixelRadius);

	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		Geo.ToPaintGeometry(FVector2D(Size.X, Size.Y), FSlateLayoutTransform(FVector2D(TopLeft.X, TopLeft.Y))),
		&Brush, ESlateDrawEffect::None, Color);
}

void RectOutline(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
	const FLinearColor& Color, const float Thickness)
{
	TArray<FVector2f> Points;
	Points.Reserve(5);
	Points.Add(PixelTopLeft);
	Points.Add(FVector2f(PixelTopLeft.X + PixelSize.X, PixelTopLeft.Y));
	Points.Add(FVector2f(PixelTopLeft.X + PixelSize.X, PixelTopLeft.Y + PixelSize.Y));
	Points.Add(FVector2f(PixelTopLeft.X,               PixelTopLeft.Y + PixelSize.Y));
	Points.Add(PixelTopLeft);

	FSlateDrawElement::MakeLines(
		OutDrawElements, LayerId, Geo.ToPaintGeometry(),
		MoveTemp(Points), ESlateDrawEffect::None, Color, /*bAntialias=*/ true, Thickness);
}

void RoundedRectOutline(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
	const float PixelCornerRadius, const FLinearColor& Color, const float Thickness)
{
	// Pure line outline (no brush, no interior fill) so this matches the
	// gamepad's look and never paints a background behind the shape.
	// Trace the perimeter clockwise: TL corner arc → top edge → TR arc →
	// right edge → BR arc → bottom edge → BL arc → left edge → close.
	// Straight edges are implicit — MakeLines connects consecutive points.

	const float R = FMath::Clamp(PixelCornerRadius, 0.f, 0.5f * FMath::Min(PixelSize.X, PixelSize.Y));
	const float L = PixelTopLeft.X;
	const float T = PixelTopLeft.Y;
	const float Rt = PixelTopLeft.X + PixelSize.X;
	const float B  = PixelTopLeft.Y + PixelSize.Y;

	constexpr int32 ArcSegments = 4;

	TArray<FVector2f> Points;
	Points.Reserve(4 * (ArcSegments + 1) + 1);

	// Screen space: +X right, +Y down.  0°=right, 90°=down, 180°=left, 270°=up.
	auto AddArc = [&Points, R, ArcSegments](const FVector2f& Center, float StartDeg, float EndDeg)
	{
		for (int32 i = 0; i <= ArcSegments; ++i)
		{
			const float Deg = FMath::Lerp(StartDeg, EndDeg, static_cast<float>(i) / ArcSegments);
			const float Rad = FMath::DegreesToRadians(Deg);
			Points.Add(FVector2f(Center.X + FMath::Cos(Rad) * R, Center.Y + FMath::Sin(Rad) * R));
		}
	};

	AddArc(FVector2f(L + R,  T + R), 180.f, 270.f); // top-left
	AddArc(FVector2f(Rt - R, T + R), 270.f, 360.f); // top-right
	AddArc(FVector2f(Rt - R, B - R),   0.f,  90.f); // bottom-right
	AddArc(FVector2f(L + R,  B - R),  90.f, 180.f); // bottom-left

	if (Points.Num() > 0)
	{
		// Copy into a local first — TArray::Add asserts if the argument's
		// address lies within the array's own storage (self-reference guard).
		const FVector2f LoopClose = Points[0];
		Points.Add(LoopClose); // close the loop
	}

	FSlateDrawElement::MakeLines(
		OutDrawElements, LayerId, Geo.ToPaintGeometry(),
		MoveTemp(Points), ESlateDrawEffect::None, Color, /*bAntialias=*/ true, Thickness);
}

void FilledRect(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	FBrushScratch& Scratch, const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
	const FLinearColor& Color)
{
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		Geo.ToPaintGeometry(FVector2D(PixelSize.X, PixelSize.Y), FSlateLayoutTransform(FVector2D(PixelTopLeft.X, PixelTopLeft.Y))),
		&Scratch.WhiteBrush, ESlateDrawEffect::None, Color);
}

void FilledRoundedRect(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	FBrushScratch& Scratch, const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
	const float PixelCornerRadius, const FLinearColor& Color)
{
	FSlateBrush& Brush = Scratch.AddRoundedBrush(PixelCornerRadius);
	FSlateDrawElement::MakeBox(
		OutDrawElements, LayerId,
		Geo.ToPaintGeometry(FVector2D(PixelSize.X, PixelSize.Y), FSlateLayoutTransform(FVector2D(PixelTopLeft.X, PixelTopLeft.Y))),
		&Brush, ESlateDrawEffect::None, Color);
}

FVector2f MeasureText(const FString& Text, const FSlateFontInfo& Font)
{
	// Guard FSlateApplication access matching how the manager gates it
	// elsewhere.  If Slate isn't up or the renderer isn't ready (shutdown /
	// early init), return a heuristic size derived from the font info so
	// callers can still lay out geometry deterministically.  This function
	// only reports a size; whether the caller then draws text is the caller's
	// decision (CenteredText draws unconditionally, which is fine — Slate
	// itself handles a missing renderer downstream).
	if (!FSlateApplication::IsInitialized())
	{
		return FVector2f(Text.Len() * Font.Size * 0.6f, Font.Size);
	}

	const FSlateRenderer* const Renderer = FSlateApplication::Get().GetRenderer();
	if (!Renderer)
	{
		return FVector2f(Text.Len() * Font.Size * 0.6f, Font.Size);
	}
	const TSharedRef<FSlateFontMeasure> FontMeasure = Renderer->GetFontMeasureService();
	const FVector2D Size = FontMeasure->Measure(Text, Font);
	return FVector2f(static_cast<float>(Size.X), static_cast<float>(Size.Y));
}

void CenteredText(
	FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
	const FVector2f& PixelCenter, const FString& Text, const FSlateFontInfo& Font,
	const FLinearColor& Color)
{
	const FVector2f Size = MeasureText(Text, Font);
	const FVector2f TopLeft(PixelCenter.X - Size.X * 0.5f, PixelCenter.Y - Size.Y * 0.5f);

	FSlateDrawElement::MakeText(
		OutDrawElements, LayerId,
		Geo.ToPaintGeometry(FVector2D(Size.X, Size.Y), FSlateLayoutTransform(FVector2D(TopLeft.X, TopLeft.Y))),
		Text, Font, ESlateDrawEffect::None, Color);
}

} // namespace OnScreenInputsDraw

#endif // !UE_BUILD_SHIPPING
