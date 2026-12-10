// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Styling/SlateBrush.h"
#include "Templates/UniquePtr.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

class FScopedTransaction;
class UTexture2D;

enum class ENiagaraPoint2DCanvasDomain : uint8
{
	UnitSquare,	// [0,1] on both axes, Y down the canvas
	Centered	// origin-centered, Y up the canvas, scaled to fit the points
};

enum class ENiagaraPoint2DCanvasShape : uint8
{
	Points,
	Polyline,
	Polygon
};

DECLARE_DELEGATE_RetVal(int32, FOnGetNiagaraPoint2DCount);
DECLARE_DELEGATE_RetVal_OneParam(FVector2f, FOnGetNiagaraPoint2D, int32 /*Index*/);
DECLARE_DELEGATE_RetVal_OneParam(TOptional<FVector2f>, FOnGetNiagaraPoint2DDirection, int32 /*Index*/);
DECLARE_DELEGATE_TwoParams(FOnSetNiagaraPoint2D, int32 /*Index*/, const FVector2f& /*NewPosition*/);
DECLARE_DELEGATE_TwoParams(FOnInsertNiagaraPoint2D, int32 /*Index*/, const FVector2f& /*Position*/);
DECLARE_DELEGATE_OneParam(FOnDeleteNiagaraPoint2D, int32 /*Index*/);
DECLARE_DELEGATE_OneParam(FOnNiagaraPoint2DSelected, int32 /*Index*/);
DECLARE_DELEGATE_OneParam(FOnNiagaraPoint2DPostEditChange, EPropertyChangeType::Type);

/**
 * Canvas for editing an ordered list of 2D points by dragging handles.
 * Holds no data: the ownersupplies points through delegates and keeps its own property, transactions and notification.
 * A drag batches into one transaction - OnPreEditChange on mouse-down, OnSetPoint plus an Interactive
 * OnPostEditChange per move, then a terminal ValueSet OnPostEditChange and OnEditFinished.
 */
class SNiagaraPoint2DCanvas : public SLeafWidget
{
public:
	static constexpr float DefaultCanvasSize = 256.0f;

	SLATE_BEGIN_ARGS(SNiagaraPoint2DCanvas)
		: _Domain(ENiagaraPoint2DCanvasDomain::UnitSquare)
		, _Shape(ENiagaraPoint2DCanvasShape::Polygon)
		, _GridDivisions(4)
		, _ShowGrid(true)
		, _CanEditStructure(false)
		, _ViewOrigin(FVector2f::ZeroVector)
		, _LockedViewExtent(FVector2f::ZeroVector)
		, _ReferenceOpacity(1.0f)
	{}
		SLATE_ATTRIBUTE(ENiagaraPoint2DCanvasDomain, Domain)
		SLATE_ATTRIBUTE(ENiagaraPoint2DCanvasShape, Shape)
		SLATE_ATTRIBUTE(int32, GridDivisions)
		SLATE_ATTRIBUTE(bool, ShowGrid)
		/** Enables insert and delete through the context menu and the Delete key. */
		SLATE_ATTRIBUTE(bool, CanEditStructure)
		/** Leave unset to disable selection entirely. */
		SLATE_ATTRIBUTE(int32, SelectedPoint)
		/** Value the Centered view sits on; the plot spans this plus or minus the view extent. */
		SLATE_ATTRIBUTE(FVector2f, ViewOrigin)
		/** Pins a Centered view to these half-extents. A zero component auto-fits that axis instead. */
		SLATE_ATTRIBUTE(FVector2f, LockedViewExtent)
		SLATE_ATTRIBUTE(UTexture2D*, ReferenceTexture)
		SLATE_ATTRIBUTE(float, ReferenceOpacity)
		SLATE_ARGUMENT(FText, DragTransactionDescription)
		SLATE_EVENT(FOnGetNiagaraPoint2DCount, OnGetPointCount)
		SLATE_EVENT(FOnGetNiagaraPoint2D, OnGetPoint)
		/** Direction in point space, drawn as a short indicator line. */
		SLATE_EVENT(FOnGetNiagaraPoint2DDirection, OnGetPointDirection)
		/** Must not notify; the canvas drives notification around it. */
		SLATE_EVENT(FOnSetNiagaraPoint2D, OnSetPoint)
		SLATE_EVENT(FOnInsertNiagaraPoint2D, OnInsertPoint)
		SLATE_EVENT(FOnDeleteNiagaraPoint2D, OnDeletePoint)
		SLATE_EVENT(FOnNiagaraPoint2DSelected, OnSelectionChanged)
		SLATE_EVENT(FSimpleDelegate, OnPreEditChange)
		SLATE_EVENT(FOnNiagaraPoint2DPostEditChange, OnPostEditChange)
		SLATE_EVENT(FSimpleDelegate, OnEditFinished)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Insert a point halfway along the edge leading into / leaving Index. */
	void InsertPointBefore(int32 Index);
	void InsertPointAfter(int32 Index);

	void DeleteSelectedPoint();

	/** Points the view box excludes. They are drawn as markers on the border and cannot be grabbed. */
	int32 GetOutOfViewPointCount() const;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual bool SupportsKeyboardFocus() const override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

private:
	int32 GetPointCount() const;
	FVector2f GetPoint(int32 Index) const;
	bool IsClosed() const;
	bool HasConnectingLines() const;
	bool IsPointInView(const FVector2f& Point) const;
	int32 GetSelectedPoint() const;
	void SetSelectedPoint(int32 Index);

	FVector2D GetPlotOrigin(const FGeometry& Geometry) const;
	float GetPlotSize(const FGeometry& Geometry) const;
	FVector2D GetPlotCenter(const FGeometry& Geometry) const;
	void UpdateViewExtent() const;
	FVector2D PointToLocal(const FGeometry& Geometry, const FVector2f& Point) const;
	FVector2f LocalToPoint(const FGeometry& Geometry, const FVector2D& LocalPos) const;
	FVector2D DirectionToLocal(const FVector2f& Direction) const;
	FVector2D ClampToPlot(const FGeometry& Geometry, const FVector2D& LocalPos) const;

	int32 HitTestPoint(const FGeometry& Geometry, const FVector2D& LocalPos) const;
	int32 HitTestEdge(const FGeometry& Geometry, const FVector2D& LocalPos) const;
	void ShowContextMenu(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, int32 HitIndex);
	void EndDragTransaction();

	TAttribute<ENiagaraPoint2DCanvasDomain> Domain;
	TAttribute<ENiagaraPoint2DCanvasShape> Shape;
	TAttribute<int32> GridDivisions;
	TAttribute<bool> ShowGrid;
	TAttribute<bool> CanEditStructure;
	TAttribute<int32> SelectedPoint;
	TAttribute<FVector2f> ViewOrigin;
	TAttribute<FVector2f> LockedViewExtent;
	TAttribute<UTexture2D*> ReferenceTexture;
	TAttribute<float> ReferenceOpacity;
	FText DragTransactionDescription;

	FOnGetNiagaraPoint2DCount OnGetPointCount;
	FOnGetNiagaraPoint2D OnGetPoint;
	FOnGetNiagaraPoint2DDirection OnGetPointDirection;
	FOnSetNiagaraPoint2D OnSetPoint;
	FOnInsertNiagaraPoint2D OnInsertPoint;
	FOnDeleteNiagaraPoint2D OnDeletePoint;
	FOnNiagaraPoint2DSelected OnSelectionChanged;
	FSimpleDelegate OnPreEditChange;
	FOnNiagaraPoint2DPostEditChange OnPostEditChange;
	FSimpleDelegate OnEditFinished;

	/** False when the owner left SelectedPoint unset, which disables selection. */
	bool bSupportsSelection = false;

	int32 DraggingPoint = INDEX_NONE;
	mutable int32 HoveredPoint = INDEX_NONE;
	mutable FVector2f ViewExtent = FVector2f(1.0f, 1.0f);
	TUniquePtr<FScopedTransaction> ActiveTransaction;

	/** Rebuilt lazily when the texture changes; mutable because OnPaint is const. */
	mutable FSlateBrush ReferenceBrush;
	mutable TWeakObjectPtr<UTexture2D> WeakCachedReferenceTexture;
};
