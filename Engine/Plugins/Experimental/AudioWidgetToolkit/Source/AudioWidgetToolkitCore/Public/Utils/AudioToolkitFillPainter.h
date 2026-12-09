// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "Rendering/RenderingCommon.h"
#include "Settings/AudioToolkitFillPainterSettings.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

class FSlateWindowElementList;
class ISlateViewport;
struct FGeometry;

namespace UE::Audio::WidgetToolkit
{
	// Per-call inputs for one fill paint pass.
	struct FAudioToolkitFillPaintParams
	{
		// 0..1 portion of the travel the fill covers, from travel start (bottom / left).
		float FillAmount = 1.0f;

		// 0..1 position along the travel below which nothing is painted, so the fill spans FillStart..FillAmount.
		float FillStart = 0.0f;

		EOrientation FillOrientation = Orient_Vertical;

		// Corner radius of the rounded-rect fill, in slate units; 0 keeps the cheap square-cornered paint paths.
		float CornerRadius = 0.0f;

		// Content of the injected procedural fill (procedural mode); null until its first successful Update.
		TSharedPtr<const ISlateViewport> ProceduralViewport;

		// Inherited tint from the paint pass's FWidgetStyle, multiplied into every painted color.
		FLinearColor WidgetStyleTint = FLinearColor::White;

		// Draw effect applied to every painted element (e.g. the disabled look).
		ESlateDrawEffect DrawEffects = ESlateDrawEffect::None;
	};

	namespace FillPainter
	{
		// Draws the value fill into InFillAreaGeometry, styled by InFill.
		// Gradients are anchored to the full geometry and banded along the resolved GradientMode; solid and gradient fills honor the params' CornerRadius through Slate's rounded-box shader.
		// A Radial gradient tessellates a center-anchored circular mesh instead, its ramp ending at GradientEndpoint.
		// Brush and procedural content is anchored to the full geometry and revealed by clipping to the fill portion; a rounded brush draws as a rounded box, while rounded procedural content approximates the caps with stacked clipped strips.
		// Paints nothing while the fill's bShowFill reads false.
		// Returns the layer id painted on.
		UE_API int32 PaintFill(FSlateWindowElementList& OutDrawElements, const int32 InLayerId, const FGeometry& InFillAreaGeometry, const FAudioToolkitFillPainterSettingsSlate& InFill, const FAudioToolkitFillPaintParams& InParams);
	}
}

#undef UE_API
