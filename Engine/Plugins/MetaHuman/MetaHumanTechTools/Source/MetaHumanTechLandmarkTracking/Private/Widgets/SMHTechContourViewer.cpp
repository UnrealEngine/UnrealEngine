// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMHTechContourViewer.h"

#include "MHTechCurveController.h"
#include "Polygon2.h"
#include "Styling/AppStyle.h"

namespace
{
	TAutoConsoleVariable<bool> CVarShowFullCurve{ TEXT("mh.TechTools.ShowFullCurve"), false, TEXT("Show frame curves constructed with the full list of points"),
		ECVF_Default };
}

void SMHTechContourViewer::Construct(const FArguments& InArgs)
{
	PointSize = 5.f;
	bShouldDrawPoints = InArgs._ShouldDrawPoints;
	bShouldDrawCurves = InArgs._ShouldDrawCurves;

	DefaultCurvesColor = InArgs._DefaultCurvesColor;
	DefaultPointsColor = InArgs._DefaultPointsColor;
	HighlightedColor = InArgs._HighlightedColor;
	SelectedColor = InArgs._SelectedColor;
	DeactivatedColor = InArgs._DeactivatedColor;

	TextureBrush.SetUVRegion(FBox2f(FVector2f::ZeroVector, FVector2f(1, 1)));
	TextureBrush.ImageSize = FVector2f(1, 1);
	SMetaHumanImageViewer::Construct(
		SMetaHumanImageViewer::FArguments().Image(InArgs._Image.IsSet() ? InArgs._Image : TAttribute<const FSlateBrush*>(&TextureBrush)));
	SetNonConstBrush(&TextureBrush);
	// The base viewer reports navigation UVs; the owner must apply them to the displayed image.
	OnViewChanged.AddSPLambda(this,
		[this](FBox2f InUV)
		{
			TextureBrush.SetUVRegion(InUV);
			UpdateDisplayedDataForWidget();
			Invalidate(EInvalidateWidgetReason::Paint);
		});

	CVarShowFullCurve.AsVariable()->OnChangedDelegate().AddSP(this, &SMHTechContourViewer::UpdatePointPositionFullCurve);

	SetCursor(EMouseCursor::Default);
}

SMHTechContourViewer::~SMHTechContourViewer()
{
	CVarShowFullCurve.AsVariable()->OnChangedDelegate().RemoveAll(this);
}

void SMHTechContourViewer::GeometryChanged()
{
	SMetaHumanImageViewer::GeometryChanged();
	UpdateDisplayedDataForWidget();
}

FReply SMHTechContourViewer::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FReply Reply = FReply::Unhandled();

	if (!DragOperation.IsSet())
	{
		if (CanEditCurvesAndPoints() && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && !bIsPanning)
		{
			FVector2D MousePosition = FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

			bool bMakingSelection = ResolveSelectionForMouseClick(InMouseEvent, MousePosition);
			bool bManipulationInitiated = SetManipulationStateForMouseClick(InMouseEvent, MousePosition);

			if (!bMakingSelection && !bManipulationInitiated)
			{
				ViewState.SelectedPointIds.Empty();
				ViewState.SelectedCurveNames.Empty();
			}

			CurveDataController->SetCurveSelection(ViewState.SelectedCurveNames, false);

			Reply = FReply::Handled();
		}
		else
		{
			Reply = SMetaHumanImageViewer::OnMouseButtonDown(InGeometry, InMouseEvent);
		}
	}

	if (Reply.IsEventHandled())
	{
		Reply.CaptureMouse(SharedThis(this));
	}
	else if (InMouseEvent.GetEffectingButton() == EKeys::MiddleMouseButton)
	{
		Reply = FReply::Handled();
	}

	return Reply;
}

FReply SMHTechContourViewer::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FReply Reply = FReply::Unhandled();

	bool bWasPanning = bIsPanning;

	if (DragOperation.IsSet())
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			if (DragOperation->IsDragging())
			{
				DragOperation->DragImpl->OnEndDrag(FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition())), InMouseEvent);
			}

			DragOperation.Reset();

			Reply = FReply::Handled();
		}
	}
	else if (CanEditCurvesAndPoints() && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && !bIsPanning)
	{
		if (InMouseEvent.IsControlDown())
		{
			FVector2D LocalMouse = FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
			AddRemoveKey(LocalMouse, true);
		}
		else if (InMouseEvent.IsAltDown())
		{
			FVector2D LocalMouse = FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));
			AddRemoveKey(LocalMouse, false);
		}

		Reply = FReply::Handled();
	}
	else
	{
		Reply = SMetaHumanImageViewer::OnMouseButtonUp(InGeometry, InMouseEvent);
	}

	// If we just stopped panning, update tracker points since they can stay in offset position
	// because OnMouseMove event is not in sync with widget paint which happens every tick.
	if (bWasPanning && !bIsPanning)
	{
		UpdateDisplayedDataForWidget();
	}

	if (Reply.IsEventHandled())
	{
		Reply.ReleaseMouseCapture();
	}

	return Reply;
}

FReply SMHTechContourViewer::OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FReply RetVal = FReply::Handled();
	if (!bIsPanning && CanEditCurvesAndPoints())
	{
		FVector2D LocalMouse = FVector2D(InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()));

		if (DragOperation.IsSet())
		{
			if (!DragOperation->IsDragging() && DragOperation->AttemptDragStart(InMouseEvent))
			{
				DragOperation->DragImpl->OnBeginDrag(LocalMouse, InMouseEvent);
			}
			else if (DragOperation->IsDragging())
			{
				DragOperation->DragImpl->OnDrag(LocalMouse, InMouseEvent);
			}

			return RetVal;
		}
		else
		{
			ResolveHighlightingForMouseMove(LocalMouse);
		}
	}

	RetVal = SMetaHumanImageViewer::OnMouseMove(InGeometry, InMouseEvent);
	// UpdatePointPosition when panning should be called after Image Mouse Move as UV gets updated
	if (bIsPanning)
	{
		UpdateDisplayedDataForWidget();
	}

	return RetVal;
}

FReply SMHTechContourViewer::OnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	FReply RetVal = SMetaHumanImageViewer::OnMouseWheel(InGeometry, InMouseEvent);

	UpdateDisplayedDataForWidget();

	return RetVal;
}

FReply SMHTechContourViewer::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (CanEditCurvesAndPoints())
	{
		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			ViewState.SelectedPointIds.Empty();
			return FReply::Handled();
		}
	}

	return SMetaHumanImageViewer::OnKeyDown(MyGeometry, InKeyEvent);
}

int32 SMHTechContourViewer::OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InWidgetClippingRect,
	FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const
{
	int32 LayerId =
		SMetaHumanImageViewer::OnPaint(InArgs, InAllottedGeometry, InWidgetClippingRect, OutDrawElements, InLayerId, InWidgetStyle, bInParentEnabled);

	if (CurveDataController)
	{
		if (bShouldDrawPoints.Get())
		{
			DrawControlVertices(OutDrawElements, LayerId + 1, InAllottedGeometry);
		}

		if (bShouldDrawCurves.Get())
		{
			DrawTrackingCurves(OutDrawElements, LayerId + 1, InAllottedGeometry);

			if (CVarShowFullCurve->GetBool())
			{
				DrawTrackingCurvesFromAllPoints(OutDrawElements, LayerId + 1, InAllottedGeometry);
			}
		}

		if (DragOperation.IsSet())
		{
			DragOperation->DragImpl->OnDragOperationPaint(InAllottedGeometry, OutDrawElements, LayerId + 1);
		}
	}

	return LayerId;
}

bool SMHTechContourViewer::ContainsData() const
{
	bool bContainsData = false;

	const UMHTechContourState* ContourData = CurveDataController.IsValid() ? CurveDataController->GetContourData().Get() : nullptr;
	if (ContourData)
	{
		bContainsData = ContourData->FrameTrackingContourData.ContainsData();
	}

	return bContainsData;
}

void SMHTechContourViewer::SetTrackerImageSize(const FIntPoint& InTrackerImageSize)
{
	TrackerImageSize = FVector2D(InTrackerImageSize.X, InTrackerImageSize.Y);
	UpdateDisplayedDataForWidget();
}

void SMHTechContourViewer::ResetTrackerImageScreenRect(const FBox2D& InTrackerScreenRect)
{
	if (InTrackerScreenRect.bIsValid)
	{
		TrackerImageRect = InTrackerScreenRect;
	}
	else
	{
		TrackerImageRect = FBox2D{ FVector2D::ZeroVector, FVector2D(Geometry.GetLocalSize()) };
	}

	UpdateDisplayedDataForWidget();
}

void SMHTechContourViewer::UpdateCurveSelection(bool bClearPointSelection)
{
	ViewState.SelectedCurveNames.Empty();

	if (bClearPointSelection)
	{
		ViewState.SelectedPointIds.Empty();
	}

	if (CurveDataController.IsValid())
	{
		ViewState.SelectedCurveNames = CurveDataController->GetContourData()->GetSelectedCurves();

		for (const FString& Name : ViewState.SelectedCurveNames)
		{
			if (CurveDataController->GetContourData()->ContourIsVisible(Name))
			{
				ViewState.SelectedPointIds.Append(CurveDataController->GetPointIdsWithEndPointsForCurve(Name));
			}
		}

		UpdateDisplayedDataForWidget();
	}
}

void SMHTechContourViewer::SetDataControllerForCurrentFrame(const TSharedPtr<FMHTechCurveController> InCurveDataController)
{
	if (CurveDataController.IsValid())
	{
		// Clean-up for delegates for controller of "incorrect" frame
		CurveDataController->GetCurvesSelectedDelegate().RemoveAll(this);
		CurveDataController->TriggerContourUpdate().RemoveAll(this);
		CurveDataController->ViewportPointSelectionRetrieverDelegate().Unbind();
	}

	ViewState = FMHTechViewerStatesForFrame();
	CurveDataController = InCurveDataController;

	if (CurveDataController)
	{
		CurveDataController->TriggerContourUpdate().AddSP(this, &SMHTechContourViewer::UpdateDisplayedDataForWidget);
		CurveDataController->GetCurvesSelectedDelegate().AddSP(this, &SMHTechContourViewer::UpdateCurveSelection);
		CurveDataController->ViewportPointSelectionRetrieverDelegate().BindSP(this, &SMHTechContourViewer::GetViewportSelectedPointIds);
	}

	UpdateDisplayedDataForWidget();
}

void SMHTechContourViewer::SetEditCurvesAndPointsEnabled(bool bInCanEdit)
{
	bCanEditPointsAndCurves = bInCanEdit;
}

void SMHTechContourViewer::SetCurvesColor(FLinearColor InColor)
{
	DefaultCurvesColor = InColor;
}

void SMHTechContourViewer::SetPointsColor(FLinearColor InColor)
{
	DefaultPointsColor = InColor;
}

void SMHTechContourViewer::SetPointsSize(float InSize)
{
	PointSize = InSize;
}

void SMHTechContourViewer::ResetView()
{
	SMetaHumanImageViewer::ResetView();
	UpdateDisplayedDataForWidget();
}

void SMHTechContourViewer::UpdateDisplayedDataForWidget()
{
	if (CurveDataController.IsValid())
	{
		FBox2D UV = GetImageAttribute().Get()->GetUVRegion();
		FVector2D WidgetSize = FVector2D(GetPaintSpaceGeometry().GetLocalSize());

		ViewState.SplineDensePoints.Empty();
		ViewState.SplineDensePointsImageSpace = CurveDataController->GetDensePointsForVisibleCurves();
		for (TPair<FString, TArray<FVector2D>>& DensePoints : ViewState.SplineDensePointsImageSpace)
		{
			TArray<FVector2D> WidgetSpacePoints;
			for (const FVector2D& Point : DensePoints.Value)
			{
				WidgetSpacePoints.Add(GetPointPositionOnScreen(Point, UV, WidgetSize));
			}
			ViewState.SplineDensePoints.Add(DensePoints.Key, WidgetSpacePoints);
		}

		ViewState.ControlVerticesForDraw = CurveDataController->GetAllVisibleControlVertices();
		for (FMHTechControlVertex& Point : ViewState.ControlVerticesForDraw)
		{
			Point.PointPosition = GetPointPositionOnScreen(Point.PointPosition, UV, WidgetSize);
			Point.LinePoints = GetPointAtPosition(Point.PointPosition);
		}

		if (CVarShowFullCurve->GetBool())
		{
			UpdatePointPositionFullCurve(nullptr);
		}
	}
	else
	{
		ViewState.SplineDensePointsImageSpace.Empty();
		ViewState.SplineDensePoints.Empty();
		ViewState.ControlVerticesForDraw.Empty();
	}
}

// This function is only used as advanced comparison tool, when Cvar to show full curve is enabled
void SMHTechContourViewer::UpdatePointPositionFullCurve(IConsoleVariable* InVar)
{
	if (CurveDataController.IsValid())
	{
		FBox2D UV = GetImageAttribute().Get()->GetUVRegion();
		FVector2D WidgetSize = FVector2D(GetPaintSpaceGeometry().GetLocalSize());

		ViewState.AllDensePointsForSplines.Empty();
		TMap<FString, TArray<FVector2D>> DenseSplinePoints = CurveDataController->GetFullSplineDataForVisibleCurves();
		for (const TPair<FString, TArray<FVector2D>>& DensePoints : DenseSplinePoints)
		{
			TArray<FVector2D> WidgetSpacePoints;
			for (const FVector2D& Point : DensePoints.Value)
			{
				WidgetSpacePoints.Add(GetPointPositionOnScreen(Point, UV, WidgetSize));
			}
			ViewState.AllDensePointsForSplines.Add(DensePoints.Key, WidgetSpacePoints);
		}
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

void SMHTechContourViewer::AddRemoveKey(const FVector2D& InMousePos, bool bAdd)
{
	TPair<FString, FVector2D> ClosestInsertionData = GetClosestInsertionPosition(InMousePos, DistanceToCurveForHighlighting);

	if (!ClosestInsertionData.Key.IsEmpty())
	{
		if (CurveDataController->AddRemoveKey(ClosestInsertionData.Value, ClosestInsertionData.Key, bAdd))
		{
			UpdateCurveSelection(true);
		}
	}
}

bool SMHTechContourViewer::CanEditCurvesAndPoints() const
{
	const FVector2D WidgetSize = FVector2D(GetPaintSpaceGeometry().GetLocalSize());
	return CurveDataController && bCanEditPointsAndCurves && TrackerImageSize.X > 0 && TrackerImageSize.Y > 0 && WidgetSize.X > 0 && WidgetSize.Y > 0;
}

FVector2D SMHTechContourViewer::GetPointPositionOnScreen(const FVector2D& InImagePosition, const FBox2D& InUV, const FVector2D& InWidgetSize) const
{
	if (TrackerImageSize.X <= 0 || TrackerImageSize.Y <= 0 || InUV.GetSize().X <= 0 || InUV.GetSize().Y <= 0)
	{
		return FVector2D::ZeroVector;
	}
	return (InImagePosition / TrackerImageSize - InUV.Min) * InWidgetSize / InUV.GetSize();
}

FVector2D SMHTechContourViewer::GetPointPositionOnImage(const FVector2D& InScreenPosition, bool bUseImageUV) const
{
	const FVector2D WidgetSize = FVector2D(GetPaintSpaceGeometry().GetLocalSize());
	if (WidgetSize.X <= 0 || WidgetSize.Y <= 0)
	{
		return FVector2D::ZeroVector;
	}
	const FBox2D UV = bUseImageUV ? FBox2D(GetImageAttribute().Get()->GetUVRegion()) : FBox2D(FVector2D::ZeroVector, FVector2D(1, 1));
	return (InScreenPosition / WidgetSize * UV.GetSize() + UV.Min) * TrackerImageSize;
}

TSet<int32>& SMHTechContourViewer::GetViewportSelectedPointIds()
{
	return ViewState.SelectedPointIds;
}

FLinearColor SMHTechContourViewer::GetPointColor(const int32 InPointID) const
{
	// Highlighted point should override any previously set colors
	if (InPointID == ViewState.HighlightedPointID)
	{
		return HighlightedColor;
	}

	FLinearColor Color = DefaultPointsColor;
	TArray<FString> CurveNames = CurveDataController->GetCurveNamesForPointId(InPointID);
	bool bActive = false;

	for (const FString& CurveName : CurveNames)
	{
		const TPair<bool, bool> SelectedAndActiveStatus = CurveDataController->GetCurveSelectedAndActiveStatus(CurveName);
		bActive |= SelectedAndActiveStatus.Value;
	}

	if (ViewState.SelectedPointIds.Contains(InPointID))
	{
		Color = SelectedColor;
	}
	else if (!bActive)
	{
		Color = DeactivatedColor;
	}

	return Color;
}

FLinearColor SMHTechContourViewer::GetCurveColor(const FString& InCurveName) const
{
	FLinearColor Color = DefaultCurvesColor;
	const TPair<bool, bool> SelectedActiveState = CurveDataController->GetCurveSelectedAndActiveStatus(InCurveName);

	if (InCurveName == ViewState.HighlightedCurveName)
	{
		Color = HighlightedColor;
	}
	else if (SelectedActiveState.Key)
	{
		Color = SelectedColor;
	}
	else if (!SelectedActiveState.Value)
	{
		Color = DeactivatedColor;
	}

	return Color;
}

TPair<FString, FVector2D> SMHTechContourViewer::GetClosestInsertionPosition(const FVector2D& InMousePosition, const float InDistanceToCheck) const
{
	FString CurveName;
	FVector2D ClosestCurveInsertionPoint;
	float RefinedSmallestDistance = TNumericLimits<float>::Max();

	FVector2D MouseImagePosition = GetPointPositionOnImage(InMousePosition);
	TMap<FString, int32> ClosestPoints = GetClosestSplinePointOnCurves(InMousePosition, InDistanceToCheck);

	for (const TPair<FString, int32>& PairData : ClosestPoints)
	{
		TArray<FVector2D> Points = ViewState.SplineDensePointsImageSpace[PairData.Key];
		int32 Itr = PairData.Value;

		if (Itr > 0)
		{
			const FVector2D ClosestPointToSegment = FMath::ClosestPointOnSegment2D(MouseImagePosition, Points[Itr - 1], Points[Itr]);
			const double Distance = FVector2D::Distance(MouseImagePosition, ClosestPointToSegment);

			if (Distance < RefinedSmallestDistance && Distance < InDistanceToCheck)
			{
				RefinedSmallestDistance = Distance;
				CurveName = PairData.Key;
				ClosestCurveInsertionPoint = ClosestPointToSegment;
			}
		}
		if (Itr < Points.Num() - 1)
		{
			const FVector2D ClosestPointToSegment = FMath::ClosestPointOnSegment2D(MouseImagePosition, Points[Itr + 1], Points[Itr]);
			const double Distance = FVector2D::Distance(MouseImagePosition, ClosestPointToSegment);

			if (Distance < RefinedSmallestDistance && Distance < InDistanceToCheck)
			{
				RefinedSmallestDistance = Distance;
				CurveName = PairData.Key;
				ClosestCurveInsertionPoint = ClosestPointToSegment;
			}
		}
	}

	return { CurveName, ClosestCurveInsertionPoint };
}

TMap<FString, int32> SMHTechContourViewer::GetClosestSplinePointOnCurves(const FVector2D& InMousePosition, const float InDistanceToCheck) const
{
	TMap<FString, int32> ClosestPoints;

	// Checking distance between mouse and curve data in image space
	FVector2D MouseImagePosition = GetPointPositionOnImage(InMousePosition);
	for (const TPair<FString, TArray<FVector2D>>& DenseCurveData : ViewState.SplineDensePointsImageSpace)
	{
		float SmallestDistance = TNumericLimits<float>::Max();
		int32 ClosestPointIterator = -1;
		int32 PointIterator = -1;

		for (const FVector2D& Point : DenseCurveData.Value)
		{
			++PointIterator;
			double CalcDistance = FVector2D::Distance(MouseImagePosition, Point);
			if (CalcDistance < SmallestDistance)
			{
				SmallestDistance = CalcDistance;
				ClosestPointIterator = PointIterator;
			}
		}

		if (ClosestPointIterator != -1)
		{
			ClosestPoints.Add(DenseCurveData.Key, ClosestPointIterator);
		}
	}

	return ClosestPoints;
}

static TArray<FVector2f> ToVector2fArray(const TArray<FVector2D>& InPoints)
{
	TArray<FVector2f> OutPoints;
	OutPoints.Reserve(InPoints.Num());
	for (const FVector2D& Point : InPoints)
	{
		OutPoints.Add(FVector2f(Point));
	}
	return OutPoints;
}

void SMHTechContourViewer::DrawControlVertices(FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FGeometry& AllottedGeometry) const
{
	FPaintGeometry MyGeometry = AllottedGeometry.ToPaintGeometry();

	for (const FMHTechControlVertex& Point : ViewState.ControlVerticesForDraw)
	{
		FLinearColor Color = GetPointColor(Point.PointId);
		FSlateDrawElement::MakeLines(OutDrawElements, InLayerId, MyGeometry, ToVector2fArray(Point.LinePoints), ESlateDrawEffect::None, Color, true, 2.f);
	}
}

void SMHTechContourViewer::DrawTrackingCurves(FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FGeometry& AllottedGeometry) const
{
	FPaintGeometry MyGeometry = AllottedGeometry.ToPaintGeometry();

	for (const TPair<FString, TArray<FVector2D>>& Points : ViewState.SplineDensePoints)
	{
		if (Points.Value.Num() > 1)
		{
			FLinearColor Color = GetCurveColor(Points.Key);
			FSlateDrawElement::MakeLines(OutDrawElements, InLayerId, MyGeometry, ToVector2fArray(Points.Value), ESlateDrawEffect::None, Color, true, 1.5f);
		}
	}
}

// This function is only used as advanced comparison tool, when Cvar to show full curve is enabled
void SMHTechContourViewer::DrawTrackingCurvesFromAllPoints(FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FGeometry& AllottedGeometry) const
{
	FPaintGeometry MyGeometry = AllottedGeometry.ToPaintGeometry();

	for (const TPair<FString, TArray<FVector2D>>& Points : ViewState.AllDensePointsForSplines)
	{
		if (Points.Value.Num() > 1)
		{
			FLinearColor Color = FLinearColor::Blue;
			FSlateDrawElement::MakeLines(OutDrawElements, InLayerId, MyGeometry, ToVector2fArray(Points.Value), ESlateDrawEffect::None, Color, true, 1.5f);
		}
	}
}

void SMHTechContourViewer::ResolveHighlightingForMouseMove(const FVector2D& InMousePosition)
{
	ViewState.HighlightedCurveName.Empty();
	ViewState.HighlightedPointID = 0;

	bool bCheckCurveHighlight = bShouldDrawCurves.Get();
	if (bShouldDrawPoints.Get())
	{
		bCheckCurveHighlight &= !SetHighlightingFromPoint(InMousePosition);
	}

	if (bCheckCurveHighlight)
	{
		SetHighlightingFromCurve(InMousePosition);
	}
}

void SMHTechContourViewer::ResolveSelectionFromMarquee(const FSlateRect& InSelectionMarquee)
{
	ViewState.SelectedPointIds.Empty();
	ViewState.SelectedCurveNames.Empty();

	if (bShouldDrawCurves.Get() || bShouldDrawPoints.Get())
	{
		for (const FMHTechControlVertex& Point : ViewState.ControlVerticesForDraw)
		{
			if (InSelectionMarquee.ContainsPoint(FVector2f(Point.PointPosition)))
			{
				ViewState.SelectedPointIds.Add(Point.PointId);
			}
		}

		CurveDataController->ResolveCurveSelectionFromSelectedPoints(ViewState.SelectedPointIds);
	}
}

void SMHTechContourViewer::PopulateSelectionListForMouseClick()
{
	bool bSelectionHandledForCurves = false;
	if (ViewState.SelectedCurveNames.Contains(ViewState.HighlightedCurveName))
	{
		ViewState.SelectedCurveNames.Remove(ViewState.HighlightedCurveName);
		for (const int32 ID : CurveDataController->GetPointIdsWithEndPointsForCurve((ViewState.HighlightedCurveName)))
		{
			ViewState.SelectedPointIds.Remove(ID);
		}
		bSelectionHandledForCurves = true;
	}
	else if (!ViewState.HighlightedCurveName.IsEmpty())
	{
		ViewState.SelectedCurveNames.Add(ViewState.HighlightedCurveName);
		ViewState.SelectedPointIds.Append(CurveDataController->GetPointIdsWithEndPointsForCurve(ViewState.HighlightedCurveName));

		bSelectionHandledForCurves = true;
	}

	if (!bSelectionHandledForCurves)
	{
		if (ViewState.SelectedPointIds.Contains(ViewState.HighlightedPointID))
		{
			ViewState.SelectedPointIds.Remove(ViewState.HighlightedPointID);
			for (const FString& CurveName : CurveDataController->GetCurveNamesForPointId(ViewState.HighlightedPointID))
			{
				ViewState.SelectedCurveNames.Remove(CurveName);
			}
		}
		else if (ViewState.HighlightedPointID > 0)
		{
			ViewState.SelectedPointIds.Add(ViewState.HighlightedPointID);
			CurveDataController->ResolveCurveSelectionFromSelectedPoints(ViewState.SelectedPointIds);
		}
	}
}

TArray<FVector2D> SMHTechContourViewer::GetPointAtPosition(const FVector2D& InScreenPosition) const
{
	const UE::Geometry::TPolygon2<float> Poly = UE::Geometry::FPolygon2f::MakeCircle(PointSize, LinesPerCircle);
	TArray<FVector2D> Point;
	Point.Reserve(Poly.GetVertices().Num());
	for (const UE::Math::TVector2<float>& Vert : Poly.GetVertices())
	{
		Point.Add(FVector2D(Vert.X, Vert.Y) + InScreenPosition);
	}

	return Point;
}

bool SMHTechContourViewer::SetHighlightingFromPoint(const FVector2D& InMousePos)
{
	for (const FMHTechControlVertex& Point : ViewState.ControlVerticesForDraw)
	{
		if (FVector2D::Distance(InMousePos, Point.PointPosition) < PointSize + 1)
		{
			ViewState.HighlightedPointID = Point.PointId;

			if (Point.bIsSinglePointCurve)
			{
				ViewState.HighlightedCurveName = Point.CurveNames.Last();
			}

			return true;
		}
	}

	return false;
}

bool SMHTechContourViewer::SetHighlightingFromCurve(const FVector2D& InMousePos)
{
	bool bSuccess = false;
	TPair<FString, FVector2D> CurveInsertionData = GetClosestInsertionPosition(InMousePos, DistanceToCurveForHighlighting);

	if (!CurveInsertionData.Key.IsEmpty())
	{
		ViewState.HighlightedCurveName = CurveInsertionData.Key;
		bSuccess = true;
	}

	return bSuccess;
}

bool SMHTechContourViewer::ResolveSelectionForMouseClick(const FPointerEvent& InMouseEvent, const FVector2D& InMousePos)
{
	bool bIsSelecting = false;

	if (InMouseEvent.IsShiftDown())
	{
		PopulateSelectionListForMouseClick();
		bIsSelecting = true;
	}
	else if (!ViewState.HighlightedCurveName.IsEmpty() && !ViewState.SelectedCurveNames.Contains(ViewState.HighlightedCurveName))
	{
		ViewState.SelectedCurveNames.Empty();
		ViewState.SelectedPointIds.Empty();

		ViewState.SelectedCurveNames.Add(ViewState.HighlightedCurveName);
		ViewState.SelectedPointIds.Append(CurveDataController->GetPointIdsWithEndPointsForCurve(ViewState.HighlightedCurveName));

		bIsSelecting = true;
	}
	else if (ViewState.HighlightedPointID > 0 && !ViewState.SelectedPointIds.Contains(ViewState.HighlightedPointID))
	{
		ViewState.SelectedCurveNames.Empty();
		ViewState.SelectedPointIds.Empty();
		ViewState.SelectedPointIds.Add(ViewState.HighlightedPointID);
		bIsSelecting = true;
	}

	return bIsSelecting;
}

bool SMHTechContourViewer::SetManipulationStateForMouseClick(const FPointerEvent& InMouseEvent, const FVector2D& InMousePos)
{
	bool bClickedOnSelectedCurve = ViewState.SelectedCurveNames.Contains(ViewState.HighlightedCurveName);
	bool bClickedOnSelectedPoint = ViewState.SelectedPointIds.Contains(ViewState.HighlightedPointID);
	bool bMovingPoints = bClickedOnSelectedPoint && !InMouseEvent.IsControlDown() && !InMouseEvent.GetModifierKeys().AnyModifiersDown();
	bool bMovingCurves = bClickedOnSelectedCurve && !InMouseEvent.IsControlDown() && !InMouseEvent.GetModifierKeys().AnyModifiersDown();
	bool bMovingSelectionMarque = (!bMovingPoints && !bMovingCurves) && InMouseEvent.IsShiftDown();

	if (bMovingPoints)
	{
		TUniquePtr<FMHTechPointDragOperation> KeyDrag = MakeUnique<FMHTechPointDragOperation>();
		KeyDrag->Initialize(CurveDataController, ViewState.SelectedPointIds);
		KeyDrag->OnGetPositionOnImageDelegate.BindSP(this, &SMHTechContourViewer::GetPointPositionOnImage);

		DragOperation = FMHTechCurveEditorDelayedDrag(InMousePos, InMouseEvent.GetEffectingButton());
		DragOperation->DragImpl = MoveTemp(KeyDrag);
	}
	else if (bMovingCurves)
	{
		TUniquePtr<FMHTechPointDragOperation> KeyDrag = MakeUnique<FMHTechPointDragOperation>();
		KeyDrag->Initialize(CurveDataController, ViewState.SelectedPointIds);
		KeyDrag->OnGetPositionOnImageDelegate.BindSP(this, &SMHTechContourViewer::GetPointPositionOnImage);

		DragOperation = FMHTechCurveEditorDelayedDrag(InMousePos, InMouseEvent.GetEffectingButton());
		DragOperation->DragImpl = MoveTemp(KeyDrag);
	}
	else if (bMovingSelectionMarque)
	{
		TUniquePtr<FMHTechMarqueSelectOperation> DrawMarque = MakeUnique<FMHTechMarqueSelectOperation>();
		DrawMarque->Initialize(CurveDataController);
		DrawMarque->ResolveMarqueeSelectionDelegate.BindSP(this, &SMHTechContourViewer::ResolveSelectionFromMarquee);

		DragOperation = FMHTechCurveEditorDelayedDrag(InMousePos, InMouseEvent.GetEffectingButton());
		DragOperation->DragImpl = MoveTemp(DrawMarque);
	}

	return bMovingPoints || bMovingCurves || bMovingSelectionMarque;
}

void SMHTechContourViewer::SetTexture(UTexture2D* InTexture)
{
	if (Texture.Get() == InTexture)
	{
		return;
	}
	Texture.Reset(InTexture);
	TextureBrush.SetResourceObject(InTexture);
	// Restore briefly clears the texture before replacing it during undo/redo. Retain its dimensions and UVs.
	if (InTexture)
	{
		const FVector2f ImageSize(InTexture->GetSizeX(), InTexture->GetSizeY());
		if (TextureBrush.GetImageSize() != ImageSize)
		{
			TextureBrush.ImageSize = ImageSize;
			ResetView();
		}
	}
	UpdateDisplayedDataForWidget();
}
