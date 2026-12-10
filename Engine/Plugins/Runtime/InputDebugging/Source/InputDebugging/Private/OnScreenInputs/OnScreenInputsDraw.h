// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "Styling/SlateBrush.h"

class FSlateWindowElementList;
struct FGeometry;
struct FSlateFontInfo;

/**
 * Shared procedural draw primitives for the OnScreenInputs debug overlay.
 *
 * The gamepad, mouse and keyboard widgets all paint outlines, filled shapes and
 * centered glyphs through these free functions — one implementation for the
 * shared shapes and text so the three widgets stay visually consistent. Some
 * specialized paths, such as trails and the gamepad outline, remain local to
 * their widgets.
 *
 * FILLED shapes require a per-paint FBrushScratch: RoundedBox brushes must
 * outlive the FSlateDrawElement that references them (until the draw list is
 * submitted), so we keep them in a pre-reserved pool that never reallocates
 * mid-paint.  Each widget owns one FBrushScratch member and calls Reset() at
 * the top of OnPaint.  The pool self-guards on capacity; callers do not need
 * to check HasSpace() before adding.
 */
namespace OnScreenInputsDraw
{
	/**
	 * Per-paint brush pool. Pre-reserved so AddRoundedBrush() never reallocates during a
	 * paint — that keeps the FSlateBrush* handed to MakeBox valid until submit.
	 * Reset() keeps capacity; AddRoundedBrush() handles overflow safely.
	 */
	struct FBrushScratch
	{
		UE_NONCOPYABLE(FBrushScratch);
		static constexpr int32 Capacity = 256;

		TArray<FSlateBrush> Pool;
		FSlateBrush         WhiteBrush;

		FBrushScratch()
		{
			Pool.Reserve(Capacity);

			WhiteBrush = FSlateBrush();
			WhiteBrush.DrawAs   = ESlateBrushDrawType::Image;
			WhiteBrush.ImageSize = FVector2f(1.f, 1.f);
			WhiteBrush.TintColor = FSlateColor(FLinearColor::White);
		}

		void Reset() { Pool.Reset(); }             // keeps capacity
		bool HasSpace() const { return Pool.Num() < Capacity; }

		/**
		 * Append a flat-fill RoundedBox brush with the given pixel corner radius.
		 * Returns a REFERENCE into Pool; the reference is stable until the next
		 * Reset() as long as Pool's reserved capacity isn't exceeded.  If capacity
		 * IS exhausted this function returns a shared fallback brush configured
		 * with DrawAs = NoDrawType and skips the append, so we never reallocate
		 * and dangle prior brush pointers.  Handing the fallback to MakeBox
		 * safely produces NO visual output for that draw call — the overflowed
		 * element is silently dropped rather than corrupting the render batch.
		 *
		 * Threading: the fallback static is mutated on every overflow, which is
		 * fine because Slate paint (and therefore every caller of this method)
		 * runs on the game thread — no cross-thread contention.
		 */
		FSlateBrush& AddRoundedBrush(const float PixelCornerRadius)
		{
			if (!HasSpace())
			{
				static FSlateBrush Overflow;
				Overflow.DrawAs = ESlateBrushDrawType::NoDrawType;
				return Overflow;
			}
			FSlateBrush& Brush = Pool.AddDefaulted_GetRef();
			Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
			Brush.OutlineSettings = FSlateBrushOutlineSettings(
				FVector4(PixelCornerRadius, PixelCornerRadius, PixelCornerRadius, PixelCornerRadius));
			Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
			Brush.OutlineSettings.Color = FSlateColor(FLinearColor::Transparent);
			Brush.OutlineSettings.Width = 0.f;
			Brush.TintColor = FSlateColor(FLinearColor::White);
			return Brush;
		}
	};

	/** Convert a normalized (0..1) point to widget-local pixels. */
	FORCEINLINE FVector2f NormalizedToLocal(const FVector2f& Normalized, const FVector2f& LocalSize)
	{
		return FVector2f(Normalized.X * LocalSize.X, Normalized.Y * LocalSize.Y);
	}

	/** Multi-segment circle OUTLINE centered at PixelCenter. */
	void CircleOutline(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		const FVector2f& PixelCenter, const float PixelRadius,
		const FLinearColor& Color, const float Thickness, const int32 Segments = 28);

	/** Filled circle (via a RoundedBox brush with radius = half size). */
	void FilledCircle(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		FBrushScratch& Scratch, const FVector2f& PixelCenter, const float PixelRadius,
		const FLinearColor& Color);

	/** Rectangle OUTLINE via a 5-point closed polyline. */
	void RectOutline(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
		const FLinearColor& Color, const float Thickness);

	/**
	 * Rounded-rectangle OUTLINE — pure MakeLines polyline (straight edges +
	 * quarter-circle corners), matching the gamepad's line-based look.  No
	 * brush, no interior fill, so nothing shows behind the shape.
	 */
	void RoundedRectOutline(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
		const float PixelCornerRadius, const FLinearColor& Color, const float Thickness);

	/** Filled flat rectangle (white brush × color). */
	void FilledRect(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		FBrushScratch& Scratch, const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
		const FLinearColor& Color);

	/** Filled rounded rectangle. */
	void FilledRoundedRect(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		FBrushScratch& Scratch, const FVector2f& PixelTopLeft, const FVector2f& PixelSize,
		const float PixelCornerRadius, const FLinearColor& Color);

	/** Draw a string centered on PixelCenter using the font measure service. */
	void CenteredText(
		FSlateWindowElementList& OutDrawElements, const int32 LayerId, const FGeometry& Geo,
		const FVector2f& PixelCenter, const FString& Text, const FSlateFontInfo& Font,
		const FLinearColor& Color);

	/** Measure a string's pixel size with the given font (for keycap sizing). */
	FVector2f MeasureText(const FString& Text, const FSlateFontInfo& Font);
}

#endif // !UE_BUILD_SHIPPING
