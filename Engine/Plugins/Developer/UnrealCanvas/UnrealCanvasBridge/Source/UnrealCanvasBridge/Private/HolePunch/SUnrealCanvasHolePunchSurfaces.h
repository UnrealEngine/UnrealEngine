// Copyright Epic Games, Inc. All Rights Reserved.
//
// The punched surfaces after the first (UUnrealCanvasHolePunchBinding::GetSurfaces):
// a compare grid's other tiles, a split's other pane, a face's other video
// tiles. Each is a 3D viewport (cameras shared by link key) or, for a video,
// a media tier with its own clip and transport, at its own rect, with the
// surface's caption over its lower left corner. The first surface keeps the
// panel's own punch, with its curtain, media tier and wipe.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SConstraintCanvas;
class UUnrealCanvasHolePunchBinding;
struct FUnrealCanvasHolePunchRect;

class SUnrealCanvasHolePunchSurfaces : public SCompoundWidget
{
public:
	/** Where a surface's rect (CSS pixels of the page) sits in this widget's space. */
	DECLARE_DELEGATE_RetVal_OneParam(FMargin, FRectToOffset, const FUnrealCanvasHolePunchRect&);

	SLATE_BEGIN_ARGS(SUnrealCanvasHolePunchSurfaces) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UUnrealCanvasHolePunchBinding>, Binding)
		/** Where keyboard focus returns when a camera drag ends (the web browser). */
		SLATE_ARGUMENT(TSharedPtr<SWidget>, KeyForwardTarget)
		SLATE_EVENT(FRectToOffset, RectToOffset)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** The caption drawn over a punched surface, in the page's caption style.
	 *  Collapsed while the text is empty. */
	static TSharedRef<SWidget> MakeCaption(TAttribute<FString> Text);

private:
	/** Adds or removes viewports so there is one per surface in the rect. */
	void SyncSurfaceCount(int32 Count);

	TWeakObjectPtr<UUnrealCanvasHolePunchBinding> Binding;
	TWeakPtr<SWidget> KeyForwardTarget;
	FRectToOffset RectToOffset;
	TSharedPtr<SConstraintCanvas> Canvas;
	TArray<TSharedRef<SWidget>> SurfaceWidgets;
	/** When the rect first named fewer surfaces than there are viewports, or 0. */
	double ShrinkSince = 0.0;
};
