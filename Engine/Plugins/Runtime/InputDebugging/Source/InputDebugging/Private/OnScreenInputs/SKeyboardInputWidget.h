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
 * Paints the keyboard portion of the KBM panel.
 *
 * Renders a dynamic left-to-right, wrapping list of keycaps for keys that are
 * currently held OR still lingering after release, ordered by
 * FOnScreenInputState::PressedKeyOrder (press order — survives release so
 * keycaps don't jump). The processor's IsKeyboardKey() gate is the sole content
 * classifier (see the PressedKeyOrder block comment in OnScreenInputState.h);
 * this widget applies only the layout-driven cutoff described below.
 *
 * Keys that would wrap past the bottom of the writable region are dropped
 * from this frame's paint (the loop breaks); if you're mashing dozens of
 * keys at once, the trailing ones won't show.
 *
 * Visual states:
 *   HELD   — key is in PressedKeys        → filled green + label
 *   FADING — key is in ReleaseTime only   → outline * alpha, where
 *                                           alpha = 1 - elapsed / LingerSec
 *   UNSTAMPED — in PressedKeyOrder but in neither map → drawn at full alpha.
 *                This is an anomaly state; PruneKeyboardLinger cannot evict it
 *                because it only scans ReleaseTime.
 *
 * The manager's PruneKeyboardLinger() drops entries once elapsed >= LingerSec.
 * Both this widget and the manager read FOnScreenInputsStyle::
 * KeyboardLingerDuration directly and Style::ReloadFromConfig clamps that
 * value to a positive minimum on load, so the fade alpha hits 0 at the same
 * point the manager evicts — no need for a widget-side clamp.
 */
class SKeyboardInputWidget : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SKeyboardInputWidget)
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
	/** Human-readable label for an FKey — remaps long "Left Shift"-style names to short forms. */
	static FString GetKeyCapLabel(const FKey& Key);

	const FOnScreenInputState* State = nullptr;
	mutable OnScreenInputsDraw::FBrushScratch BrushScratch;
};

#endif // !UE_BUILD_SHIPPING
