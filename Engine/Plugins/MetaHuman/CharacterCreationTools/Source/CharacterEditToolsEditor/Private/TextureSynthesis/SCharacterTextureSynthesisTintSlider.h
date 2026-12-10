// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

/**
 * The tint slider of the texture synthesis inputs (SCharacterTextureSynthesisInputs): a horizontal bar of the slices' colors, each
 * slice an equal part of the bar with its color at the part's center, and a handle on the current slice. A press or
 * drag moves in whole slices and reports each slice it reaches (a preview); the release reports the slice to commit,
 * once, when the drag reached any slice. Left and Right step one slice and commit. The engine's color slider
 * (SColorSlider) is private to AppFramework, and SSlider drags only while Slate holds its mouse capture and steps in
 * float values, so this draws the same gradient, selector and border brushes itself.
 */
class SCharacterTextureSynthesisTintSlider : public SLeafWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnSlice, int32);
	DECLARE_DELEGATE_RetVal(TConstArrayView<FLinearColor>, FGetSliceColors);

	SLATE_BEGIN_ARGS(SCharacterTextureSynthesisTintSlider)
	{}

		/**
		 * The color of each slice, left to right; empty while there are no slices (the bar is drawn empty). A view of colors
		 * the owner keeps, so painting copies none.
		 */
		SLATE_EVENT(FGetSliceColors, SliceColors)

		/** The current slice; unset draws no handle (the values differ or cannot be read). */
		SLATE_ATTRIBUTE(TOptional<int32>, Slice)

		/** A drag reached another slice. */
		SLATE_EVENT(FOnSlice, OnSliceDragged)

		/** A drag that reached a slice was released, or a key stepped: the slice to commit. */
		SLATE_EVENT(FOnSlice, OnSliceCommitted)

	SLATE_END_ARGS()

	SCharacterTextureSynthesisTintSlider();

	void Construct(const FArguments& InArgs);

	/** The slice under InLocalX of a bar InWidth wide with InNumSlices slices: each slice is an equal part of the bar. */
	static int32 GetSliceAt(float InLocalX, float InWidth, int32 InNumSlices);

	/** The center of InSlice on a bar InWidth wide with InNumSlices slices, where its color and the handle are drawn. */
	static float GetSliceCenter(int32 InSlice, float InWidth, int32 InNumSlices);

	/** The slice colors drawn now. */
	TArray<FLinearColor> GetSliceColors() const
	{
		return TArray<FLinearColor>(GetColors());
	}

	/** Whether a press is being dragged. */
	bool IsDragging() const
	{
		return bDragging;
	}

	//~Begin SWidget interface
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual bool SupportsKeyboardFocus() const override;
	//~End SWidget interface

protected:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

private:
	TConstArrayView<FLinearColor> GetColors() const
	{
		return SliceColors.IsBound() ? SliceColors.Execute() : TConstArrayView<FLinearColor>();
	}

	void DragTo(const FGeometry& InGeometry, const FVector2f& InScreenPosition);
	void EndDrag();

	FGetSliceColors SliceColors;
	TAttribute<TOptional<int32>> Slice;
	FOnSlice OnSliceDragged;
	FOnSlice OnSliceCommitted;

	bool bDragging = false;
	/** Whether the drag reported a slice, so its release commits. */
	bool bDragReported = false;
	/** The slice the drag last reported, or the slice it started on. */
	int32 DragSlice = INDEX_NONE;
};
