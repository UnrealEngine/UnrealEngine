// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PreviewDeviceScreenGeometry.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

/**
 * Draws a preview device's physical screen geometry (rounded corners, camera cutout, safe-area outline) over a viewport:
 * letterboxes to ScreenAspect, rotates the geometry by quarter turns, and paints feathered occlusion fans.
 * Hosts bind attributes for live state (editor) or set launch-time constants (standalone game).
 */
class SPreviewDeviceOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPreviewDeviceOverlay)
		: _Geometry(nullptr)
		, _ScreenOrientation(0)
		, _ScreenAspect(0.0f)
		, _CornerColor(FColor(0, 0, 0, 255))
		, _DrawSafeZoneOutline(false)
	{}
		// Geometry to draw; nullptr or unset geometry paints nothing.
		SLATE_ATTRIBUTE(const FPreviewDeviceScreenGeometry*, Geometry)
		// On-screen orientation as quarter turns from landscape (left edge -> top edge per turn).
		SLATE_ATTRIBUTE(int32, ScreenOrientation)
		// Width/height aspect to letterbox the screen rect to; 0 fills the widget.
		SLATE_ATTRIBUTE(float, ScreenAspect)
		SLATE_ATTRIBUTE(FColor, CornerColor)
		// Whether the safe-area outline may draw; the PreviewDeviceGeometry.DebugSafeZoneOutline CVar must also be enabled.
		SLATE_ATTRIBUTE(bool, DrawSafeZoneOutline)
	SLATE_END_ARGS()

	ENGINE_API void Construct(const FArguments& InArgs);

	ENGINE_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	TAttribute<const FPreviewDeviceScreenGeometry*> Geometry;
	TAttribute<int32> ScreenOrientation;
	TAttribute<float> ScreenAspect;
	TAttribute<FColor> CornerColor;
	TAttribute<bool> DrawSafeZoneOutline;
};

#if PLATFORM_DESKTOP

namespace UE::PreviewDeviceOverlay
{
	// Activates the device geometry overlay and/or safe zones on the game viewport, in any configuration.
	// Shipping strips only the command-line bootstrap, so shipped games must opt in through this call.
	// Pass bAllowRuntimeRotation only when the caller owns the orientation; hosts that mirror an editor viewport must leave it false so the preview cannot drift from what the editor shows.
	ENGINE_API void Activate(const FPreviewDeviceScreenGeometry& Geometry, int32 Orientation, bool bShowGeometryOverlay, bool bApplySafeZones, bool bAllowRuntimeRotation = false);
}

#endif // PLATFORM_DESKTOP
