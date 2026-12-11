// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

class FCanvas;
class IToolsContextRenderAPI;
class UCharacterTattooBuilderConfig;
struct FCharacterTattooBuilderLayer;

/**
 * The selected layer's gizmo in the viewport: frame box, rotate handle at (.5, -.18), 8 resize handles and a centre
 * move handle, in a plane frozen at press (the anchor's posed tangent plane). Sizes and colours from Config->Viewport.Gizmo*.
 */
class FCharacterTattooBuilderGizmo
{
public:
	enum class EHandle : uint8
	{
		None,
		Center,
		Rotate,
		ResizeLeft,
		ResizeRight,
		ResizeTop,
		ResizeBottom,
		ResizeTopLeft,
		ResizeTopRight,
		ResizeBottomLeft,
		ResizeBottomRight,
	};

	/** The frame of a layer in world space: centre, unit right/up/normal (posed), half size in cm. */
	struct FFrame
	{
		FGuid LayerId;
		FVector Center = FVector::ZeroVector;
		FVector Right = FVector::RightVector;
		FVector Up = FVector::UpVector;
		FVector Normal = FVector::ForwardVector;
		FVector2D HalfSizeCm = FVector2D::ZeroVector;
		bool bValid = false;
	};

	/** Sets the frame to draw and hit-test (invalid hides the gizmo). */
	void SetFrame(const FFrame& InFrame);
	const FFrame& GetFrame() const;

	/** Handle under InPixel (nearest within GizmoHandlePickRadiusPixels x InDpiScale), projected through InRenderAPI's view. */
	EHandle HitTest(const FVector2D& InPixel, float InDpiScale, TNotNull<const UCharacterTattooBuilderConfig*> InConfig, IToolsContextRenderAPI* InRenderAPI) const;

	/** Frame lines and rotate stem (SDPG_Foreground) at +N x GizmoSurfaceOffsetCm. */
	void Render(IToolsContextRenderAPI* InRenderAPI, TNotNull<const UCharacterTattooBuilderConfig*> InConfig, EHandle InHighlighted) const;
	/** Handle discs at pixel sizes x DPI. */
	void DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI, TNotNull<const UCharacterTattooBuilderConfig*> InConfig, EHandle InHighlighted) const;

private:
	FFrame Frame;
};
