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
 * Paints the gamepad panel of the OnScreenInputs debug overlay.
 *
 * Everything is drawn procedurally in OnPaint via the shared OnScreenInputsDraw
 * primitives (the same functions the mouse and keyboard widgets use) — no
 * textures, no external assets, and no per-widget copy of the draw plumbing.
 * Filled shapes are backed by a per-frame OnScreenInputsDraw::FBrushScratch,
 * cleared at the top of each paint; the scratch pre-reserves its pool so the
 * FSlateBrush* handed to MakeBox stay valid until the draw list is submitted.
 *
 * The widget is a leaf.  It only READS FOnScreenInputState (const pointer
 * supplied at construction, owned by FOnScreenInputsManager) — const makes
 * the read-only contract enforceable by the compiler.  Ownership and lifetime
 * are decoupled by design: the widget can briefly outlive the state during
 * teardown, so FOnScreenInputsManager::Hide() calls DetachState() (nulling
 * this pointer) BEFORE freeing the state, and OnPaint early-outs on a null
 * pointer — so a surviving widget ref paints nothing instead of dereferencing
 * freed memory.
 */
class SGamepadInputWidget : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SGamepadInputWidget)
		: _State(nullptr)
	{}
		SLATE_ARGUMENT(const FOnScreenInputState*, State)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Clear the non-owning state pointer so subsequent paints early-out. */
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
	// ------------------------------------------------------------------
	// Draw helpers — each is responsible for one visual element or group.
	// Every helper returns the next available layer id.
	// ------------------------------------------------------------------

	int32 DrawBodyOutline    (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawTouchpad       (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawSpecialButtons (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawDPad           (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawFaceButtons    (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawBumpers        (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawTriggers       (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;
	int32 DrawSticks         (FSlateWindowElementList& OutDrawElements, const FGeometry& Geo, const int32 LayerId) const;

	/** Shared state, read-only, never mutated. */
	const FOnScreenInputState* State = nullptr;

	/** Per-frame brush pool for filled shapes — cleared at the top of each OnPaint. */
	mutable OnScreenInputsDraw::FBrushScratch BrushScratch;
};

#endif // !UE_BUILD_SHIPPING
