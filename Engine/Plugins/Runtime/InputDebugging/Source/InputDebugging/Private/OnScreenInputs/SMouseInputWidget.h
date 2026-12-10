// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if !UE_BUILD_SHIPPING

#include "OnScreenInputsDraw.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

struct FOnScreenInputState;

/**
 * Paints the mouse portion of the KBM panel.
 *
 * Full-height column on the right of the overlay.  Silhouette from top to
 * bottom: two buttons (LMB / RMB) split by a vertical divider, a rounded-rect
 * wheel band drawn BELOW the seam (see SMouseInputWidget.cpp layout note),
 * body outline enclosing all of the above, and a small axis-aligned pill as
 * a stylized "tail" beneath the body.  Reads FOnScreenInputState — never
 * writes.
 *
 * Live-state only: LMB / RMB / MMB fill instantly on press and drop instantly
 * on release (no linger fade — the mouse silhouette wants a live feel).  On a
 * scroll event the wheel briefly displays a half-band green fill with a '^'
 * or 'v' chevron polyline (not a filled triangle glyph), decaying to unlit
 * over ~0.4s.
 */
class SMouseInputWidget : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SMouseInputWidget)
		: _State(nullptr)
	{}
		SLATE_ARGUMENT(const FOnScreenInputState*, State)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Null the non-owning state pointer so subsequent paints early-out (teardown). */
	void DetachState() { State = nullptr; }

	//~ Begin SLeafWidget interface
	virtual int32 OnPaint(
		const FPaintArgs& Args,
		const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements,
		const int32 LayerId,
		const FWidgetStyle& InWidgetStyle,
		const bool bParentEnabled) const override;

	virtual FVector2D ComputeDesiredSize(float) const override;
	//~ End SLeafWidget interface

private:
	const FOnScreenInputState* State = nullptr;

	/** Per-paint brush pool — cleared at the top of every OnPaint. */
	mutable OnScreenInputsDraw::FBrushScratch BrushScratch;
};

#endif // !UE_BUILD_SHIPPING
