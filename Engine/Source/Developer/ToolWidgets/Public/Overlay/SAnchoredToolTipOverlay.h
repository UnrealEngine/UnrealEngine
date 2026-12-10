// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API TOOLWIDGETS_API

class SCanvas;
class SToolTip;

namespace UE::ToolWidgets
{

/**
 * Implement SToolTip for a caller whose hover source is not a widget.
 * Matches the summon delay, offset, edge flipping and fade-in of widget tooltips.
 *
 * Place as a fill-sized child of the surface the tooltip should stay inside.
 */
class SAnchoredToolTipOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnchoredToolTipOverlay)
	{
		// Spans its parent, so any hit-testable layer would hide input from siblings beneath.
		_Visibility = EVisibility::HitTestInvisible;
	}
		/** Empty hides it. */
		SLATE_ATTRIBUTE(FText, ToolTipText)

		/** Local-space point to sit beside. Unset follows the cursor. */
		SLATE_ATTRIBUTE(TOptional<FVector2f>, AnchorPosition)

		/** Unset follows Slate.TooltipSummonDelay. */
		SLATE_ATTRIBUTE(TOptional<float>, SummonDelayOverride)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

	//~ Begin SWidget Interface
	UE_API virtual void Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget Interface

private:
	TOptional<FVector2f> ResolveAnchorPosition() const;

	/** Flipped to the far side of the anchor where the tooltip would leave the parent. */
	FVector2D GetToolTipPosition() const;
	FVector2D GetToolTipSize() const;

	float GetSummonDelay() const;

	TAttribute<FText> ToolTipText;
	TAttribute<TOptional<FVector2f>> AnchorPosition;
	TAttribute<TOptional<float>> SummonDelayOverride;

	TSharedPtr<SToolTip> ToolTipWidget;

	FText ShownText;

	float ElapsedHoverTime = 0.0f;

	/** Resolved by Tick, because the slot attributes are pulled later, during layout. */
	TOptional<FVector2f> CachedAnchorPosition;
	FVector2f CachedLocalSize = FVector2f::ZeroVector;
	FVector2f CachedToolTipSize = FVector2f::ZeroVector;
};

} // namespace UE::ToolWidgets

#undef UE_API
