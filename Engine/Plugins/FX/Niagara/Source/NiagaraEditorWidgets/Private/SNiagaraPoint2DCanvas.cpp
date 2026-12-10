// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraPoint2DCanvas.h"

#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InputCoreTypes.h"
#include "Layout/Clipping.h"
#include "Layout/Geometry.h"
#include "Math/Color.h"
#include "Rendering/DrawElements.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "NiagaraPoint2DCanvas"

namespace NiagaraPoint2DCanvasPrivate
{
	constexpr float Padding = 8.0f;
	constexpr float HandleRadius = 5.0f;
	constexpr float HandleHitRadius = 8.0f;
	constexpr float EdgeHitRadius = 8.0f;
	constexpr float DirectionPixels = 16.0f;
	constexpr float MinViewExtent = 0.6f;
	constexpr float ViewMargin = 1.2f;

	const FLinearColor BackgroundColor(0.04f, 0.04f, 0.04f, 1.0f);
	const FLinearColor MinorGridColor(0.18f, 0.18f, 0.18f, 1.0f);
	const FLinearColor MajorGridColor(0.35f, 0.35f, 0.35f, 1.0f);
	const FLinearColor AxisColor(0.50f, 0.50f, 0.50f, 1.0f);
	const FLinearColor LineColor(0.95f, 0.85f, 0.20f, 1.0f);
	const FLinearColor DirectionColor(1.0f, 0.0f, 0.0f, 1.0f);
	const FLinearColor HandleColor(1.0f, 1.0f, 1.0f, 1.0f);
	const FLinearColor HandleHoverColor(0.40f, 0.85f, 1.0f, 1.0f);
	const FLinearColor HandleSelectedColor(0.95f, 0.6f, 0.1f, 1.0f);
	const FLinearColor OffViewColor(0.90f, 0.35f, 0.35f, 1.0f);

	static float DistSquaredToSegment(const FVector2D& P, const FVector2D& A, const FVector2D& B)
	{
		const FVector2D AB = B - A;
		const double LenSq = AB.SizeSquared();
		const double T = LenSq > UE_SMALL_NUMBER ? FMath::Clamp(FVector2D::DotProduct(P - A, AB) / LenSq, 0.0, 1.0) : 0.0;
		return (float)(P - (A + AB * T)).SizeSquared();
	}
}

void SNiagaraPoint2DCanvas::Construct(const FArguments& InArgs)
{
	Domain = InArgs._Domain;
	Shape = InArgs._Shape;
	GridDivisions = InArgs._GridDivisions;
	ShowGrid = InArgs._ShowGrid;
	CanEditStructure = InArgs._CanEditStructure;
	SelectedPoint = InArgs._SelectedPoint;
	ViewOrigin = InArgs._ViewOrigin;
	LockedViewExtent = InArgs._LockedViewExtent;
	ReferenceTexture = InArgs._ReferenceTexture;
	ReferenceOpacity = InArgs._ReferenceOpacity;
	DragTransactionDescription = InArgs._DragTransactionDescription;

	OnGetPointCount = InArgs._OnGetPointCount;
	OnGetPoint = InArgs._OnGetPoint;
	OnGetPointDirection = InArgs._OnGetPointDirection;
	OnSetPoint = InArgs._OnSetPoint;
	OnInsertPoint = InArgs._OnInsertPoint;
	OnDeletePoint = InArgs._OnDeletePoint;
	OnSelectionChanged = InArgs._OnSelectionChanged;
	OnPreEditChange = InArgs._OnPreEditChange;
	OnPostEditChange = InArgs._OnPostEditChange;
	OnEditFinished = InArgs._OnEditFinished;

	bSupportsSelection = InArgs._SelectedPoint.IsSet();

	if (DragTransactionDescription.IsEmpty())
	{
		DragTransactionDescription = LOCTEXT("DragPoint", "Move Point");
	}
}

int32 SNiagaraPoint2DCanvas::GetPointCount() const
{
	return OnGetPointCount.IsBound() ? OnGetPointCount.Execute() : 0;
}

FVector2f SNiagaraPoint2DCanvas::GetPoint(int32 Index) const
{
	return OnGetPoint.IsBound() ? OnGetPoint.Execute(Index) : FVector2f::ZeroVector;
}

bool SNiagaraPoint2DCanvas::IsClosed() const
{
	return Shape.Get() == ENiagaraPoint2DCanvasShape::Polygon;
}

bool SNiagaraPoint2DCanvas::HasConnectingLines() const
{
	return Shape.Get() != ENiagaraPoint2DCanvasShape::Points;
}

bool SNiagaraPoint2DCanvas::IsPointInView(const FVector2f& Point) const
{
	// A point sitting exactly on the extent counts as visible, so the tolerance follows the scale.
	const FVector2f Delta = Point - ViewOrigin.Get();
	return FMath::Abs(Delta.X) <= ViewExtent.X * (1.0f + UE_KINDA_SMALL_NUMBER)
		&& FMath::Abs(Delta.Y) <= ViewExtent.Y * (1.0f + UE_KINDA_SMALL_NUMBER);
}

int32 SNiagaraPoint2DCanvas::GetOutOfViewPointCount() const
{
	int32 Count = 0;
	const int32 Num = GetPointCount();
	for (int32 Index = 0; Index < Num; ++Index)
	{
		Count += IsPointInView(GetPoint(Index)) ? 0 : 1;
	}
	return Count;
}

int32 SNiagaraPoint2DCanvas::GetSelectedPoint() const
{
	const int32 Index = bSupportsSelection ? SelectedPoint.Get() : INDEX_NONE;
	return (Index >= 0 && Index < GetPointCount()) ? Index : INDEX_NONE;
}

void SNiagaraPoint2DCanvas::SetSelectedPoint(int32 Index)
{
	if (bSupportsSelection)
	{
		OnSelectionChanged.ExecuteIfBound(Index);
	}
}

FVector2D SNiagaraPoint2DCanvas::GetPlotOrigin(const FGeometry& Geometry) const
{
	return FVector2D(NiagaraPoint2DCanvasPrivate::Padding, NiagaraPoint2DCanvasPrivate::Padding);
}

float SNiagaraPoint2DCanvas::GetPlotSize(const FGeometry& Geometry) const
{
	const FVector2f LocalSize = Geometry.GetLocalSize();
	return FMath::Max(0.0f, FMath::Min(LocalSize.X, LocalSize.Y) - 2.0f * NiagaraPoint2DCanvasPrivate::Padding);
}

FVector2D SNiagaraPoint2DCanvas::GetPlotCenter(const FGeometry& Geometry) const
{
	const float Size = GetPlotSize(Geometry);
	return GetPlotOrigin(Geometry) + FVector2D(Size * 0.5, Size * 0.5);
}

void SNiagaraPoint2DCanvas::UpdateViewExtent() const
{
	using namespace NiagaraPoint2DCanvasPrivate;

	// A locked extent keeps placed points aligned to what the view is pinned to, instead of drifting
	// as the auto-fit bounds change.
	// An explicit extent is the owner's number to pick, so it is not held to the auto-fit floor.
	const FVector2f Locked = LockedViewExtent.Get();
	if (Locked.X > 0.0f && Locked.Y > 0.0f)
	{
		ViewExtent = FVector2f(FMath::Max(Locked.X, UE_SMALL_NUMBER), FMath::Max(Locked.Y, UE_SMALL_NUMBER));
		return;
	}

	// Auto-fit stays uniform across both axes so a shape keeps its proportions.
	const FVector2f Origin = ViewOrigin.Get();
	float Extent = MinViewExtent;
	const int32 Num = GetPointCount();
	for (int32 Index = 0; Index < Num; ++Index)
	{
		const FVector2f Point = GetPoint(Index) - Origin;
		Extent = FMath::Max3(Extent, FMath::Abs(Point.X), FMath::Abs(Point.Y));
	}
	Extent *= ViewMargin;

	ViewExtent.X = Locked.X > 0.0f ? FMath::Max(Locked.X, UE_SMALL_NUMBER) : Extent;
	ViewExtent.Y = Locked.Y > 0.0f ? FMath::Max(Locked.Y, UE_SMALL_NUMBER) : Extent;
}

FVector2D SNiagaraPoint2DCanvas::PointToLocal(const FGeometry& Geometry, const FVector2f& Point) const
{
	const float Size = GetPlotSize(Geometry);
	if (Domain.Get() == ENiagaraPoint2DCanvasDomain::UnitSquare)
	{
		return GetPlotOrigin(Geometry) + FVector2D(Point.X * Size, Point.Y * Size);
	}

	const FVector2f Origin = ViewOrigin.Get();
	const double HalfSize = (double)Size * 0.5;
	const double ScaleX = ViewExtent.X > UE_SMALL_NUMBER ? (HalfSize / ViewExtent.X) : 0.0;
	const double ScaleY = ViewExtent.Y > UE_SMALL_NUMBER ? (HalfSize / ViewExtent.Y) : 0.0;
	return GetPlotCenter(Geometry) + FVector2D((Point.X - Origin.X) * ScaleX, -(Point.Y - Origin.Y) * ScaleY);
}

FVector2f SNiagaraPoint2DCanvas::LocalToPoint(const FGeometry& Geometry, const FVector2D& LocalPos) const
{
	const float Size = GetPlotSize(Geometry);
	if (Size <= UE_SMALL_NUMBER)
	{
		return FVector2f::ZeroVector;
	}

	if (Domain.Get() == ENiagaraPoint2DCanvasDomain::UnitSquare)
	{
		const FVector2D Unit = (LocalPos - GetPlotOrigin(Geometry)) / Size;
		return FVector2f(FMath::Clamp((float)Unit.X, 0.0f, 1.0f), FMath::Clamp((float)Unit.Y, 0.0f, 1.0f));
	}

	const FVector2f Origin = ViewOrigin.Get();
	const FVector2D Delta = LocalPos - GetPlotCenter(Geometry);
	const double HalfSize = (double)Size * 0.5;
	return FVector2f(
		(float)(Origin.X + Delta.X / HalfSize * ViewExtent.X),
		(float)(Origin.Y - Delta.Y / HalfSize * ViewExtent.Y));
}

FVector2D SNiagaraPoint2DCanvas::DirectionToLocal(const FVector2f& Direction) const
{
	const double FlipY = (Domain.Get() == ENiagaraPoint2DCanvasDomain::UnitSquare) ? 1.0 : -1.0;
	return FVector2D(Direction.X, Direction.Y * FlipY).GetSafeNormal();
}

FVector2D SNiagaraPoint2DCanvas::ClampToPlot(const FGeometry& Geometry, const FVector2D& LocalPos) const
{
	// Mouse capture lets the cursor travel well beyond the widget, so bound positions to the drawn grid.
	const FVector2D Origin = GetPlotOrigin(Geometry);
	const double Size = (double)GetPlotSize(Geometry);
	return FVector2D(
		FMath::Clamp(LocalPos.X, Origin.X, Origin.X + Size),
		FMath::Clamp(LocalPos.Y, Origin.Y, Origin.Y + Size));
}

int32 SNiagaraPoint2DCanvas::HitTestPoint(const FGeometry& Geometry, const FVector2D& LocalPos) const
{
	const float HitRadiusSq = FMath::Square(NiagaraPoint2DCanvasPrivate::HandleHitRadius);

	int32 BestIndex = INDEX_NONE;
	float BestDistSq = HitRadiusSq;
	const int32 Num = GetPointCount();
	for (int32 Index = 0; Index < Num; ++Index)
	{
		const FVector2f Point = GetPoint(Index);
		// Border markers stand in for out-of-view points, so grabbing one would move a handle the
		// user cannot see at a position that is not where they clicked.
		if (!IsPointInView(Point))
		{
			continue;
		}

		const float DistSq = (LocalPos - PointToLocal(Geometry, Point)).SizeSquared();
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			BestIndex = Index;
		}
	}
	return BestIndex;
}

int32 SNiagaraPoint2DCanvas::HitTestEdge(const FGeometry& Geometry, const FVector2D& LocalPos) const
{
	using namespace NiagaraPoint2DCanvasPrivate;

	const int32 Num = GetPointCount();
	if (Num < 2 || !HasConnectingLines())
	{
		return INDEX_NONE;
	}

	const int32 NumEdges = IsClosed() ? Num : (Num - 1);
	const float HitRadiusSq = FMath::Square(EdgeHitRadius);

	int32 BestInsertIndex = INDEX_NONE;
	float BestDistSq = HitRadiusSq;
	for (int32 Edge = 0; Edge < NumEdges; ++Edge)
	{
		const FVector2D A = PointToLocal(Geometry, GetPoint(Edge));
		const FVector2D B = PointToLocal(Geometry, GetPoint((Edge + 1) % Num));
		const float DistSq = DistSquaredToSegment(LocalPos, A, B);
		if (DistSq <= BestDistSq)
		{
			BestDistSq = DistSq;
			BestInsertIndex = Edge + 1;
		}
	}
	return BestInsertIndex;
}

void SNiagaraPoint2DCanvas::InsertPointBefore(int32 Index)
{
	const int32 Num = GetPointCount();
	if (Index < 0 || Index >= Num)
	{
		return;
	}

	const FVector2f Current = GetPoint(Index);
	FVector2f Previous;
	if (Index > 0)
	{
		Previous = GetPoint(Index - 1);
	}
	else if (IsClosed())
	{
		Previous = GetPoint(Num - 1);
	}
	else
	{
		Previous = Current + FVector2f(-0.1f, 0.0f);
	}
	OnInsertPoint.ExecuteIfBound(Index, (Previous + Current) * 0.5f);
}

void SNiagaraPoint2DCanvas::InsertPointAfter(int32 Index)
{
	const int32 Num = GetPointCount();
	if (Index < 0 || Index >= Num)
	{
		return;
	}

	const FVector2f Current = GetPoint(Index);
	FVector2f Next;
	if (Index < Num - 1)
	{
		Next = GetPoint(Index + 1);
	}
	else if (IsClosed())
	{
		Next = GetPoint(0);
	}
	else
	{
		Next = Current + FVector2f(0.1f, 0.0f);
	}
	OnInsertPoint.ExecuteIfBound(Index + 1, (Current + Next) * 0.5f);
}

void SNiagaraPoint2DCanvas::DeleteSelectedPoint()
{
	const int32 Selected = GetSelectedPoint();
	if (Selected != INDEX_NONE)
	{
		OnDeletePoint.ExecuteIfBound(Selected);
	}
}

void SNiagaraPoint2DCanvas::ShowContextMenu(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent, int32 HitIndex)
{
	const FVector2D LocalPos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	TWeakPtr<SNiagaraPoint2DCanvas> WeakSelf = SharedThis(this);

	FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection=*/true, nullptr);
	if (HitIndex != INDEX_NONE)
	{
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("PointSection", "Point"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CtxAddBefore", "Add Before"),
			LOCTEXT("CtxAddBeforeTooltip", "Insert a new point before this one."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(
					[WeakSelf, HitIndex]()
					{
						if (TSharedPtr<SNiagaraPoint2DCanvas> Canvas = WeakSelf.Pin()) { Canvas->InsertPointBefore(HitIndex); }
					}
				)
			)
		);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CtxAddAfter", "Add After"),
			LOCTEXT("CtxAddAfterTooltip", "Insert a new point after this one."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(
					[WeakSelf, HitIndex]()
					{
						if (TSharedPtr<SNiagaraPoint2DCanvas> Canvas = WeakSelf.Pin()) { Canvas->InsertPointAfter(HitIndex); }
					}
				)
			)
		);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CtxDelete", "Delete"),
			LOCTEXT("CtxDeleteTooltip", "Delete this point."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(
					[WeakSelf, HitIndex]()
					{
						if (TSharedPtr<SNiagaraPoint2DCanvas> Canvas = WeakSelf.Pin()) { Canvas->OnDeletePoint.ExecuteIfBound(HitIndex); }
					}
				)
			)
		);
		MenuBuilder.EndSection();
	}
	else
	{
		// Off a handle: insert on the nearest edge if there is one, otherwise append.
		const int32 EdgeInsert = HitTestEdge(MyGeometry, LocalPos);
		const int32 InsertIndex = (EdgeInsert != INDEX_NONE) ? EdgeInsert : GetPointCount();
		const FVector2f Position = LocalToPoint(MyGeometry, ClampToPlot(MyGeometry, LocalPos));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CtxAddPoint", "Add Point"),
			LOCTEXT("CtxAddPointTooltip", "Add a point here (on the line if over one, otherwise at the end)."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda(
					[WeakSelf, InsertIndex, Position]()
					{
						if (TSharedPtr<SNiagaraPoint2DCanvas> Canvas = WeakSelf.Pin()) { Canvas->OnInsertPoint.ExecuteIfBound(InsertIndex, Position); }
					}
				)
			)
		);
	}

	FSlateApplication::Get().PushMenu(
		SharedThis(this),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		MouseEvent.GetScreenSpacePosition(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
}

void SNiagaraPoint2DCanvas::EndDragTransaction()
{
	// Idempotent: safe from the normal mouse-up path and from capture-loss / abnormal exits.
	if (!ActiveTransaction.IsValid())
	{
		DraggingPoint = INDEX_NONE;
		return;
	}

	// Always terminate with ValueSet, so a drag ended by capture loss rather than mouse-up does not
	// leave the property system stuck in the last Interactive state.
	OnPostEditChange.ExecuteIfBound(EPropertyChangeType::ValueSet);
	OnEditFinished.ExecuteIfBound();

	ActiveTransaction.Reset();
	DraggingPoint = INDEX_NONE;
}

FVector2D SNiagaraPoint2DCanvas::ComputeDesiredSize(float) const
{
	return FVector2D(DefaultCanvasSize, DefaultCanvasSize);
}

bool SNiagaraPoint2DCanvas::SupportsKeyboardFocus() const
{
	return CanEditStructure.Get();
}

int32 SNiagaraPoint2DCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace NiagaraPoint2DCanvasPrivate;

	const bool bCentered = Domain.Get() == ENiagaraPoint2DCanvasDomain::Centered;

	// Keep the view framing stable while dragging; auto-fit otherwise.
	if (bCentered && DraggingPoint == INDEX_NONE)
	{
		UpdateViewExtent();
	}

	const FVector2D Origin = GetPlotOrigin(AllottedGeometry);
	const FVector2f OriginF(Origin);
	const float Size = GetPlotSize(AllottedGeometry);
	const FSlateBrush* WhiteBrush = FAppStyle::GetBrush("WhiteBrush");

	FSlateDrawElement::MakeBox(
		OutDrawElements,
		LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(Size, Size), FSlateLayoutTransform(OriginF)),
		WhiteBrush,
		ESlateDrawEffect::None,
		BackgroundColor
	);

	// Reference image: drawn aspect-correct (letterboxed) inside the plot so the user can trace around it.
	UTexture2D* Reference = ReferenceTexture.Get();
	const bool bHasReference = Reference != nullptr;
	if (bHasReference)
	{
		if (WeakCachedReferenceTexture.Get() != Reference)
		{
			ReferenceBrush = FSlateBrush();
			ReferenceBrush.SetResourceObject(Reference);
			ReferenceBrush.ImageSize = FVector2f((float)Reference->GetSizeX(), (float)Reference->GetSizeY());
			ReferenceBrush.DrawAs = ESlateBrushDrawType::Image;
			WeakCachedReferenceTexture = Reference;
		}

		const float TexW = (float)Reference->GetSizeX();
		const float TexH = (float)Reference->GetSizeY();
		FVector2f DrawSize(Size, Size);
		if (TexW > 0.0f && TexH > 0.0f)
		{
			const float Aspect = TexW / TexH;
			DrawSize = (Aspect >= 1.0f) ? FVector2f(Size, Size / Aspect) : FVector2f(Size * Aspect, Size);
		}
		const FVector2f DrawOffset = OriginF + (FVector2f(Size, Size) - DrawSize) * 0.5f;

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId + 1,
			AllottedGeometry.ToPaintGeometry(DrawSize, FSlateLayoutTransform(DrawOffset)),
			&ReferenceBrush,
			ESlateDrawEffect::None,
			FLinearColor(1.0f, 1.0f, 1.0f, FMath::Clamp(ReferenceOpacity.Get(), 0.0f, 1.0f))
		);
	}

	if (ShowGrid.Get())
	{
		const float GridAlpha = bHasReference ? 0.35f : 1.0f;
		const int32 Divisions = FMath::Max(GridDivisions.Get(), 1);
		TArray<FVector2f> LinePoints;
		LinePoints.SetNumUninitialized(2);
		for (int32 Index = 1; Index < Divisions; ++Index)
		{
			const float T = (float)Index / (float)Divisions;
			// Only an origin-centered view has a middle line worth drawing as an axis.
			const bool bIsAxis = bCentered && (Index == Divisions / 2);
			const FLinearColor BaseColor = bIsAxis ? AxisColor : MinorGridColor;
			const FLinearColor TintedColor = BaseColor.CopyWithNewOpacity(BaseColor.A * GridAlpha);

			LinePoints[0] = OriginF + FVector2f(T * Size, 0);
			LinePoints[1] = OriginF + FVector2f(T * Size, Size);
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), LinePoints, ESlateDrawEffect::None, TintedColor, true, 1.0f);

			LinePoints[0] = OriginF + FVector2f(0, T * Size);
			LinePoints[1] = OriginF + FVector2f(Size, T * Size);
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), LinePoints, ESlateDrawEffect::None, TintedColor, true, 1.0f);
		}

		TArray<FVector2f> Frame;
		Frame.Add(OriginF + FVector2f(0,    0));
		Frame.Add(OriginF + FVector2f(Size, 0));
		Frame.Add(OriginF + FVector2f(Size, Size));
		Frame.Add(OriginF + FVector2f(0,    Size));
		Frame.Add(OriginF + FVector2f(0,    0));
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(), Frame, ESlateDrawEffect::None, MajorGridColor.CopyWithNewOpacity(MajorGridColor.A * GridAlpha), true, 1.0f);
	}

	// Lines are clipped to the plot so a segment running off to an out-of-view point stops at the
	// border instead of being drawn across the widget's padding. Handles are not clipped, so one
	// sitting exactly on the extent still draws whole.
	OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(FVector2f(Size, Size), FSlateLayoutTransform(OriginF))));

	const int32 NumPoints = GetPointCount();
	if (NumPoints >= 2 && HasConnectingLines())
	{
		TArray<FVector2f> Polyline;
		Polyline.Reserve(NumPoints + 1);
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			Polyline.Add(FVector2f(PointToLocal(AllottedGeometry, GetPoint(Index))));
		}
		if (IsClosed())
		{
			Polyline.Add(FVector2f(PointToLocal(AllottedGeometry, GetPoint(0))));
		}

		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 3, AllottedGeometry.ToPaintGeometry(), Polyline, ESlateDrawEffect::None, LineColor, true, 2.0f);
	}

	if (OnGetPointDirection.IsBound())
	{
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			const TOptional<FVector2f> Direction = OnGetPointDirection.Execute(Index);
			if (!Direction.IsSet() || Direction.GetValue().IsNearlyZero())
			{
				continue;
			}
			const FVector2D Start = PointToLocal(AllottedGeometry, GetPoint(Index));
			TArray<FVector2f> DirectionLine = { FVector2f(Start), FVector2f(Start + DirectionToLocal(Direction.GetValue()) * DirectionPixels) };
			FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 4, AllottedGeometry.ToPaintGeometry(), DirectionLine, ESlateDrawEffect::None, DirectionColor, true, 1.0f);
		}
	}

	OutDrawElements.PopClip();

	const int32 Selected = GetSelectedPoint();
	for (int32 Index = 0; Index < NumPoints; ++Index)
	{
		const FVector2f Point = GetPoint(Index);
		const bool bInView = IsPointInView(Point);

		// An out-of-view point gets a smaller marker pinned to the border nearest it, so you can see
		// that something is out there and roughly which way, without it drawing over the padding.
		const FVector2D HandleCenter = bInView ? PointToLocal(AllottedGeometry, Point) : ClampToPlot(AllottedGeometry, PointToLocal(AllottedGeometry, Point));

		FLinearColor Color = bInView ? HandleColor : OffViewColor;
		float Radius = bInView ? HandleRadius : HandleRadius * 0.6f;
		if (Index == Selected)
		{
			Color = HandleSelectedColor;
			Radius = (bInView ? HandleRadius : HandleRadius * 0.6f) + 1.5f;
		}
		else if (bInView && (Index == DraggingPoint || Index == HoveredPoint))
		{
			Color = HandleHoverColor;
		}

		const FVector2f HandleExtent(Radius * 2.0f, Radius * 2.0f);
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			LayerId + 5,
			AllottedGeometry.ToPaintGeometry(HandleExtent, FSlateLayoutTransform(FVector2f(HandleCenter - FVector2D(Radius, Radius)))),
			WhiteBrush,
			ESlateDrawEffect::None,
			Color
		);
	}

	return LayerId + 6;
}

FReply SNiagaraPoint2DCanvas::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	if (CanEditStructure.Get() && (KeyEvent.GetKey() == EKeys::Delete || KeyEvent.GetKey() == EKeys::BackSpace) && GetSelectedPoint() != INDEX_NONE)
	{
		DeleteSelectedPoint();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SNiagaraPoint2DCanvas::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2D LocalPos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	const int32 HitIndex = HitTestPoint(MyGeometry, LocalPos);

	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (!CanEditStructure.Get())
		{
			return FReply::Unhandled();
		}
		// Select now, but summon the menu on button-up: a menu pushed on button-down is dismissed
		// by the up event that immediately follows.
		if (HitIndex != INDEX_NONE)
		{
			SetSelectedPoint(HitIndex);
		}
		return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}

	if (HitIndex == INDEX_NONE)
	{
		if (!bSupportsSelection)
		{
			return FReply::Unhandled();
		}
		SetSelectedPoint(INDEX_NONE);
		return FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}

	SetSelectedPoint(HitIndex);
	DraggingPoint = HitIndex;
	ActiveTransaction = MakeUnique<FScopedTransaction>(DragTransactionDescription);
	OnPreEditChange.ExecuteIfBound();

	FReply Reply = FReply::Handled().CaptureMouse(SharedThis(this));
	if (CanEditStructure.Get())
	{
		Reply.SetUserFocus(SharedThis(this), EFocusCause::Mouse);
	}
	return Reply;
}

FReply SNiagaraPoint2DCanvas::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (!CanEditStructure.Get())
		{
			return FReply::Unhandled();
		}
		const FVector2D LocalPos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
		ShowContextMenu(MyGeometry, MouseEvent, HitTestPoint(MyGeometry, LocalPos));
		return FReply::Handled();
	}

	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || DraggingPoint == INDEX_NONE)
	{
		return FReply::Unhandled();
	}

	EndDragTransaction();
	return FReply::Handled().ReleaseMouseCapture();
}

FReply SNiagaraPoint2DCanvas::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2D LocalPos = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));

	if (DraggingPoint == INDEX_NONE)
	{
		HoveredPoint = HitTestPoint(MyGeometry, LocalPos);
		return FReply::Unhandled();
	}

	if (DraggingPoint >= GetPointCount())
	{
		EndDragTransaction();
		return FReply::Handled().ReleaseMouseCapture();
	}

	OnSetPoint.ExecuteIfBound(DraggingPoint, LocalToPoint(MyGeometry, ClampToPlot(MyGeometry, LocalPos)));
	OnPostEditChange.ExecuteIfBound(EPropertyChangeType::Interactive);

	return FReply::Handled();
}

void SNiagaraPoint2DCanvas::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	HoveredPoint = INDEX_NONE;
}

void SNiagaraPoint2DCanvas::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	// Catches drag exits that never reach OnMouseButtonUp: focus loss, modal popup, app deactivation.
	EndDragTransaction();
}

#undef LOCTEXT_NAMESPACE
