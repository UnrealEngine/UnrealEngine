// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

/**
 * A punched surface that leaves out the page's boxes over it (FUnrealCanvasHolePunchRect::Covers). A context menu, a
 * dropdown or chrome floating over the canvas draws on the page, under the punch, so the punch must not draw there.
 * Slate only clips to the inside of a box, so with covers the content paints once per part left uncovered.
 */
class SUnrealCanvasPunchCutout : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SUnrealCanvasPunchCutout) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		/** The boxes to leave out, in fractions of the surface's size. */
		SLATE_ATTRIBUTE(TArray<FBox2f>, Covers)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	/** Bounds less InCovers, as disjoint boxes that together fill what no cover touches. Empty when the covers hide
	 *  all of it. Parts thinner than half a unit are dropped. */
	static TArray<FBox2f> Uncovered(const FBox2f& Bounds, TConstArrayView<FBox2f> InCovers);

private:
	TAttribute<TArray<FBox2f>> Covers;
};
