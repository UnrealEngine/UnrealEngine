// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Rendering/RenderingCommon.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Templates/SharedPointer.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class FSlateWindowElementList;
class ISlateViewport;
struct FGeometry;

namespace UE::Audio::WidgetToolkit
{
	// Per-call inputs for one arc fill paint pass.
	struct FAudioToolkitArcFillPaintParams
	{
		// Ring geometry, in the arc area geometry's local space.
		// Angles are radians from 12 o'clock, clockwise positive.
		// ArcSweepAngle must be non-negative; a counter-clockwise (negative) sweep is unsupported and paints nothing.
		FVector2D Center = FVector2D::ZeroVector;

		float InnerRadius = 0.0f;
		float OuterRadius = 0.0f;

		float ArcStartAngle = 0.0f;
		float ArcSweepAngle = 0.0f;

		// 0..1 portion of the sweep the fill covers, from the sweep start.
		float FillAmount = 1.0f;

		// Content of the injected procedural fill (procedural mode); null until its first successful Update.
		TSharedPtr<const ISlateViewport> ProceduralViewport;

		// Inherited tint from the paint pass's FWidgetStyle, multiplied into every painted color.
		FLinearColor WidgetStyleTint = FLinearColor::White;

		// Draw effect applied to every painted element (e.g. the disabled look).
		ESlateDrawEffect DrawEffects = ESlateDrawEffect::None;
	};

	namespace ArcFillPainter
	{
		// Draws the value fill as an annular arc, tessellated into a custom-vertex strip with feathered edges, styled by InFill.
		// Gradients follow GradientMode: stops anchor to the full sweep, or run radially from the inner edge when Vertical.
		// A brush is anchored to the arc's bounding square.
		// Procedural content draws through per-segment clipped viewports with hard edges.
		// Paints nothing while the fill's bShowFill reads false.
		// Returns the layer id painted on.
		UE_API int32 PaintArcFill(FSlateWindowElementList& OutDrawElements, const int32 InLayerId, const FGeometry& InArcAreaGeometry, const FAudioToolkitFillPainterSettingsSlate& InFill, const FAudioToolkitArcFillPaintParams& InParams);
	}
}

#undef UE_API
