// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/DelayedDrag.h"

#include "Templates/UniquePtr.h"

DECLARE_DELEGATE_RetVal_TwoParams(FVector2D, FOnMHTechGetPositionOnImage, const FVector2D&, bool bUseImageUV);

DECLARE_DELEGATE_OneParam(FOnMHTechResolveMarqueeSelection, const FSlateRect& InSelection)

class IMHTechEditorDragOperation
{
public:
	virtual ~IMHTechEditorDragOperation() = default;
	virtual void OnBeginDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) = 0;
	virtual void OnDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) = 0;
	virtual void OnEndDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) = 0;
	virtual void OnDragOperationPaint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId) = 0;
};

class FMHTechPointDragOperation : public IMHTechEditorDragOperation
{
public:
	virtual void OnBeginDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnEndDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnDragOperationPaint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId) override;

	void Initialize(TSharedPtr<class FMHTechCurveController> InCurveDataController, const TSet<int32>& InSelectedIds);

	FOnMHTechGetPositionOnImage OnGetPositionOnImageDelegate;

private:
	friend class FMHTechDragCompletionTest;

	void ApplyDragPosition(const FVector2D& InGeometry);

	TSet<int32> SelectedPointIds;
	FVector2D PreviousFramePosition;
	double DragElapsed = 0.0;
	double DragLastTime = 0.0;

	TSharedPtr<class FMHTechCurveController> CurveDataController;
};

class FMHTechMarqueSelectOperation : public IMHTechEditorDragOperation
{
public:
	virtual void OnBeginDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnEndDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void OnDragOperationPaint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId) override;

	void Initialize(TSharedPtr<class FMHTechCurveController> InCurveDataController);

	FOnMHTechResolveMarqueeSelection ResolveMarqueeSelectionDelegate;

private:
	/** The current marquee rectangle */
	FSlateRect Marquee;

	/** Real Initial Position do to the delayed drag*/
	FVector2D RealInitialPosition;

	TSharedPtr<class FMHTechCurveController> CurveDataController;
};

struct FMHTechCurveEditorDelayedDrag : FDelayedDrag
{
	// The drag implementation to use once the drag has started
	TUniquePtr<IMHTechEditorDragOperation> DragImpl;

	// Start a delayed drag operation at the specified position and effective key
	FMHTechCurveEditorDelayedDrag(FVector2D InInitialPosition, FKey InEffectiveKey) : FDelayedDrag(InInitialPosition, InEffectiveKey)
	{
		SetTriggerScaleFactor(0.01f);
	}
};
