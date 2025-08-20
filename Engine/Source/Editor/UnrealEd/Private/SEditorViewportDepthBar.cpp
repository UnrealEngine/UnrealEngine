// Copyright Epic Games, Inc. All Rights Reserved.


#include "SEditorViewportDepthBar.h"
#include "EditorViewportClient.h"
#include "Misc/CoreMiscDefines.h"
#include "EngineUtils.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Math/UnitConversion.h"
#include "WorldPartition/WorldPartition.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "EditorViewportDepthBar"

namespace UE::Editor::ViewportDepthBar::Private
{
	constexpr float IndicatorExtraHover = 2.0f;
	constexpr float MinIndicatorDifference = 2.0f;
	
	FText GetDistanceDisplayText(double Value)
	{
		if (FUnitConversion::Settings().ShouldDisplayUnits())
		{
			const TArray<EUnit>& AllDistanceUnits = FUnitConversion::Settings().GetDisplayUnits(EUnitType::Distance);
			const EUnit BaseUnit = AllDistanceUnits.Num() ? AllDistanceUnits[0] : EUnit::Centimeters;
			const FNumericUnit DisplayUnit = FUnitConversion::QuantizeUnitsToBestFit(Value, BaseUnit);
			
			const FNumberFormattingOptions Options = FNumberFormattingOptions()
				.SetMaximumFractionalDigits(2)
				.SetMinimumFractionalDigits(2);
			
			return FText::Format(
				LOCTEXT("DistanceFormat", "{0}{1}"),
				FText::AsNumber(DisplayUnit.Value, &Options),
				FText::FromString(FUnitConversion::GetUnitDisplayString(DisplayUnit.Units))
			);
		}
		return FText::Format(LOCTEXT("RawDistanceFormat", "{0}"), Value);
	}
}

void SEditorViewportDepthBar::Construct(const FArguments& InArgs, const TSharedPtr<FEditorViewportClient>& Client)
{
	WeakClient = Client;
	
	BackgroundBrush = FAppStyle::Get().GetBrush("EditorViewport.DepthBar.Background");
	SliceBrush = FAppStyle::Get().GetBrush("EditorViewport.DepthBar.Slice");
	HoveredSliceBrush = FAppStyle::Get().GetBrush("EditorViewport.DepthBar.SliceHovered");
	HoveredSliceTopBrush = FAppStyle::Get().GetBrush("EditorViewport.DepthBar.SliceTop");
	HoveredSliceBottomBrush = FAppStyle::Get().GetBrush("EditorViewport.DepthBar.SliceBottom");
	
	DepthIndicatorChildren.AddSlots(MoveTemp(const_cast<TArray<FDepthIndicatorSlot::FSlotArguments>&>(InArgs._Slots)));
	
	AddDepthLabelSlot()
	.VAlign(VAlign_Top)
	.OnGetBarPosition_Lambda([](const FBarPositions& BarPositions) { return BarPositions.BarFarPlane; })
	[
		SNew(SBorder)
		.BorderImage(BackgroundBrush)
		.Padding(6.0f, 2.0f)
		.Visibility(this, &SEditorViewportDepthBar::GetFarPlaneLabelVisibility)
		[
			SNew(STextBlock)
			.Text(this, &SEditorViewportDepthBar::GetFarPlaneText)
		]
	];
	
	AddDepthLabelSlot()
	.VAlign(VAlign_Bottom)
	.OnGetBarPosition_Lambda([](const FBarPositions& BarPositions) { return BarPositions.BarNearPlane; })
	[
		SNew(SBorder)
		.BorderImage(BackgroundBrush)
		.Padding(6.0f, 2.0f)
		.Visibility(this, &SEditorViewportDepthBar::GetNearPlaneLabelVisibility)
		[
			SNew(STextBlock)
			.Text(this, &SEditorViewportDepthBar::GetNearPlaneText)
		]
	];
}

FCursorReply SEditorViewportDepthBar::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	using namespace UE::Editor::ViewportDepthBar::Private;
	
	switch (DragTarget)
	{
		case EDragTarget::Far:
		case EDragTarget::Near:
			return FCursorReply::Cursor(EMouseCursor::ResizeUpDown);
		case EDragTarget::Slice:
			return FCursorReply::Cursor(EMouseCursor::GrabHandClosed);
		default:
			switch (HoverTarget)
			{
				case EDragTarget::Far:
				case EDragTarget::Near:
					return FCursorReply::Cursor(EMouseCursor::ResizeUpDown);
				case EDragTarget::Slice:
					return FCursorReply::Cursor(EMouseCursor::GrabHand);
				default:
					return FCursorReply::Unhandled();	
			}
	}
}

SEditorViewportDepthBar::FDepthIndicatorSlot& SEditorViewportDepthBar::GetDepthIndicatorSlot(int32 Index)
{
	return DepthIndicatorChildren[Index];
}

const SEditorViewportDepthBar::FDepthIndicatorSlot& SEditorViewportDepthBar::GetDepthIndicatorSlot(int32 Index) const
{
	return DepthIndicatorChildren[Index];
}

void SEditorViewportDepthBar::ClearDepthIndicators()
{
	DepthIndicatorChildren.Empty();
}

FReply SEditorViewportDepthBar::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	using namespace UE::Editor::ViewportDepthBar::Private;

	if (HoverTarget != EDragTarget::None)
	{
		if (const FBarPositions* Positions = GetBarPositions(MyGeometry).GetPtrOrNull())
		{
			const FVector2f MousePosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
		
			DragTarget = HoverTarget;
			if (DragTarget == EDragTarget::Slice)
			{
				DragOffset = MousePosition.Y - Positions->BarFarPlane;
			}
			
			return FReply::Handled().CaptureMouse(AsShared());
		}
	}

	return FReply::Unhandled();
}

FReply SEditorViewportDepthBar::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	using namespace UE::Editor::ViewportDepthBar::Private;

	if (DragTarget != EDragTarget::None)
	{
		TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin();
		const FBarPositions* Positions = GetBarPositions(MyGeometry).GetPtrOrNull();
		if (Client && Positions)
		{
			const FVector2f MousePosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
			
			if (Client->IsOrtho())
			{
				if (DragTarget == EDragTarget::Far)
				{
					const float ClampedBarPosition = FMath::Clamp(MousePosition.Y, Positions->BarMin, Positions->BarNearPlane - MinIndicatorDifference);
					if (ClampedBarPosition == Positions->BarMin)
					{
						Client->SetOrthographicFarPlaneOverride(TOptional<double>());
					}
					else
					{
						Client->SetOrthographicFarPlaneOverride(Positions->BarToAlignedPosition(ClampedBarPosition));
					}
					
					Client->Invalidate();
					return FReply::Handled();
				}
				if (DragTarget == EDragTarget::Near)
				{
					const float ClampedBarPosition = FMath::Clamp(MousePosition.Y, Positions->BarFarPlane + MinIndicatorDifference, Positions->BarMax);
					if (ClampedBarPosition == Positions->BarMax)
					{
						Client->SetOrthographicNearPlaneOverride(TOptional<double>());
					}
					else
					{
						Client->SetOrthographicNearPlaneOverride(Positions->BarToAlignedPosition(ClampedBarPosition));
					}
					
					Client->Invalidate();
					return FReply::Handled();
				}
				if (DragTarget == EDragTarget::Slice)
				{
					const float RawPosition = MousePosition.Y - DragOffset;
					const float ClampedBarPosition = FMath::Clamp(RawPosition, Positions->BarMin, Positions->BarMax - (Positions->BarNearPlane - Positions->BarFarPlane));
					
					Client->SetOrthographicFarPlaneOverride(Positions->BarToAlignedPosition(ClampedBarPosition));
					Client->SetOrthographicNearPlaneOverride(Positions->BarToAlignedPosition(ClampedBarPosition + (Positions->BarNearPlane - Positions->BarFarPlane)));
					
					Client->Invalidate();
					return FReply::Handled();
				}
			}
		}
	}
	else if (const FBarPositions* Positions = GetBarPositions(MyGeometry).GetPtrOrNull())
	{
		const FVector2f MousePosition = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
		
		const float HoverZone = SliderHeadHeight * 0.5f + IndicatorExtraHover;
		
		if (MousePosition.Y >= Positions->BarFarPlane - HoverZone && MousePosition.Y < Positions->BarFarPlane + HoverZone)
		{
			HoverTarget = EDragTarget::Far; 
		}
		else if (MousePosition.Y >= Positions->BarNearPlane - HoverZone && MousePosition.Y < Positions->BarNearPlane + HoverZone)
		{
			HoverTarget = EDragTarget::Near;
		}
		else if (MousePosition.Y > Positions->BarFarPlane && MousePosition.Y < Positions->BarNearPlane)
		{
			HoverTarget = EDragTarget::Slice;
		}
		else
		{
			HoverTarget = EDragTarget::None;
		}
	}
	return FReply::Unhandled();
}

FReply SEditorViewportDepthBar::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (DragTarget != EDragTarget::None)
	{
		DragTarget = EDragTarget::None;
		HoverTarget = EDragTarget::None;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

void SEditorViewportDepthBar::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SPanel::OnMouseLeave(MouseEvent);
	
	if (DragTarget == EDragTarget::None)
	{
		HoverTarget = EDragTarget::None;
	}
}

void SEditorViewportDepthBar::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	if (FBarPositions* BarPositions = GetBarPositions(AllottedGeometry).GetPtrOrNull())
	{
		FMargin Inset = Padding.Get();
	
		for (int32 ChildIndex = 0; ChildIndex < DepthIndicatorChildren.Num(); ++ChildIndex)
		{
			const FDepthIndicatorSlot& CurrentChild = GetDepthIndicatorSlot(ChildIndex);
			
			if (CurrentChild.GetBounds().IsSet())
			{
				FBoxSphereBounds Bounds = CurrentChild.GetBounds().Get();
				const FSphere Sphere = Bounds.GetSphere();
				
				const FVector Max = Sphere.Center + BarPositions->DepthSpace.GetForward() * Sphere.W;
				const FVector Min = Sphere.Center - BarPositions->DepthSpace.GetForward() * Sphere.W;
					
				const float BarMax = BarPositions->WorldToBarPosition(Max);
				const float BarMin = BarPositions->WorldToBarPosition(Min);
				const float BarSize = FMath::Max(BarMin - BarMax, 1.0f);
				
				FVector2f Offset(Inset.Left, BarMax);
				FVector2f BoundSize(AllottedGeometry.GetLocalSize().X - Inset.Left - Inset.Right, BarSize);
				FVector2f ChildDesiredSize = CurrentChild.GetWidget()->GetDesiredSize();
				
				if (ChildDesiredSize.X > BoundSize.X)
				{
					Offset.X -= (ChildDesiredSize.X - BoundSize.X) * 0.5f;
					BoundSize.X = ChildDesiredSize.X;
				}
				if (ChildDesiredSize.Y > BoundSize.Y)
				{
					Offset.Y -= (ChildDesiredSize.Y - BoundSize.Y) * 0.5f;
					BoundSize.Y = ChildDesiredSize.Y;
				}
				
				ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(CurrentChild.GetWidget(), BoundSize, FSlateLayoutTransform(Offset)));
			}
		}
		
		for (int32 ChildIndex = 0; ChildIndex < DepthLabelChildren.Num(); ++ChildIndex)
		{
			const FDepthLabelSlot& CurrentChild = DepthLabelChildren[ChildIndex];
			
			if (CurrentChild.GetWidget()->GetVisibility() != EVisibility::Visible)
			{
				continue;
			}
			
			const float BarPosition = CurrentChild.GetBarPosition(*BarPositions);
			
			FVector2f ChildDesiredSize = CurrentChild.GetWidget()->GetDesiredSize();
			FVector2f Offset(-ChildDesiredSize.X - 12.0f, BarPosition);
			
			switch (CurrentChild.GetVerticalAlignment())
			{
			case VAlign_Top:
				Offset.Y -= ChildDesiredSize.Y;
				break;
			case VAlign_Center:
			case VAlign_Fill:
				Offset.Y -= ChildDesiredSize.Y * 0.5f;
				break;
			default:
				break;
			}
			
			ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(
				CurrentChild.GetWidget(),
				Offset,
				ChildDesiredSize
			));
		}
	}	
}

FChildren* SEditorViewportDepthBar::GetChildren()
{
	return &AllChildren;
}

int32 SEditorViewportDepthBar::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace UE::Editor::ViewportDepthBar::Private;

	FSlateDrawElement::MakeBox(OutDrawElements,
		LayerId++,
		AllottedGeometry.ToPaintGeometry(),
		BackgroundBrush,
		ESlateDrawEffect::None,
		BackgroundBrush->GetTint(InWidgetStyle)
	);

	FMargin Inset = Padding.Get();
 
	if (const FBarPositions* BarPositions = GetBarPositions(AllottedGeometry).GetPtrOrNull())
	{
		const FSlateBrush* CurrentSliceBrush = HoverTarget == EDragTarget::Slice ? HoveredSliceBrush : SliceBrush;

		if (HoverTarget == EDragTarget::Slice)
		{
			LayerId = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled) + 1;
		}

		FSlateDrawElement::MakeBox(OutDrawElements,
			LayerId,
			AllottedGeometry.MakeChild(
				FVector2f(AllottedGeometry.GetLocalSize().X - Inset.Left - Inset.Right - SliderMargin * 2.0f, BarPositions->BarNearPlane - BarPositions->BarFarPlane),
				FSlateLayoutTransform(FVector2f(Inset.Left + SliderMargin, BarPositions->BarFarPlane))
			).ToPaintGeometry(),
			CurrentSliceBrush,
			ESlateDrawEffect::None,
			CurrentSliceBrush->GetTint(InWidgetStyle).CopyWithNewOpacity(0.7f)
		);
		
		if (HoverTarget != EDragTarget::Slice)
		{
			LayerId = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled) + 1;
		}
		
		FSlateDrawElement::MakeBox(OutDrawElements,
			++LayerId,
			AllottedGeometry.MakeChild(
				FVector2f(AllottedGeometry.GetLocalSize().X - Inset.Left - Inset.Right - SliderHeadMargin * 2.0f, SliderHeadHeight),
				FSlateLayoutTransform(FVector2f(Inset.Left + SliderHeadMargin, BarPositions->BarFarPlane - SliderHeadHeight * 0.5f))
			).ToPaintGeometry(),
			HoveredSliceTopBrush,
			ESlateDrawEffect::None,
			HoveredSliceTopBrush->GetTint(InWidgetStyle)
		);
		
		FSlateDrawElement::MakeBox(OutDrawElements,
			++LayerId,
			AllottedGeometry.MakeChild(
				FVector2f(AllottedGeometry.GetLocalSize().X - Inset.Left - Inset.Right - SliderHeadMargin * 2.0f, SliderHeadHeight),
				FSlateLayoutTransform(FVector2f(Inset.Left + SliderHeadMargin, BarPositions->BarNearPlane - SliderHeadHeight * 0.5f))
			).ToPaintGeometry(),
			HoveredSliceBottomBrush,
			ESlateDrawEffect::None,
			HoveredSliceBottomBrush->GetTint(InWidgetStyle)
		);
	}

	return LayerId;
}

FVector2D SEditorViewportDepthBar::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(20.0, 800.0);
}

TOptional<SEditorViewportDepthBar::FBarPositions> SEditorViewportDepthBar::GetBarPositions(const FGeometry& InGeometry) const
{
	TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin();
	if (!Client)
	{
		return TOptional<FBarPositions>();
	}
	
	const FBox WorldBounds = Client->GetWorldBounds();
	if (!WorldBounds.IsValid)
	{
		return TOptional<FBarPositions>();
	}
	
	const FDepthSpace DepthSpace(Client->GetViewTransform().GetLocation(), Client->GetForwardVector(), WorldBounds);
	
	const FMargin Inset = Padding.Get();
	
	if (Client->IsOrtho())
	{
		FBarPositions Positions
		{
			.DepthSpace = DepthSpace,
			.BarMin = Inset.Top,
			.BarMax = InGeometry.GetLocalSize().Y - Inset.Bottom
		};
		
		Positions.BarFarPlane = Positions.RelativeToBarPosition(Client->GetOrthographicFarPlaneOverride().IsSet() ? DepthSpace.AlignedToRelativePosition(Client->GetOrthographicFarPlaneOverride().GetValue()) : 1.0);
		Positions.BarNearPlane = Positions.RelativeToBarPosition(Client->GetOrthographicNearPlaneOverride().IsSet() ? DepthSpace.AlignedToRelativePosition(Client->GetOrthographicNearPlaneOverride().GetValue()) : 0.0f);
		
		return Positions;
	}
	
	return TOptional<FBarPositions>();
}

SEditorViewportDepthBar::FDepthSpace::FDepthSpace(const FVector& InOrigin, const FVector& InForward, const FBox& Bounds)
{
	Origin = InOrigin;
	Forward = InForward;
	
	const float BoundsMax = GetAlignedPosition(Bounds.Max);
	const float BoundsMin = GetAlignedPosition(Bounds.Min);
	
	if (BoundsMax > BoundsMin)
	{
		bFlipped = false;
		AlignedMax = BoundsMax;
		AlignedMin = BoundsMin;
	}
	else
	{
		bFlipped = true;
		AlignedMax = BoundsMin;
		AlignedMin = BoundsMax;
	}
}

double SEditorViewportDepthBar::FDepthSpace::GetAlignedPosition(const FVector& Position) const
{
	const FVector OriginToPosition = Position - Origin;
	const FVector ProjectedPosition = OriginToPosition.ProjectOnToNormal(Forward);
	return ProjectedPosition.Dot(Forward); 
}

double SEditorViewportDepthBar::FDepthSpace::AlignedToRelativePosition(double AlignedPosition) const
{
	const double Size = AlignedMax - AlignedMin;
	return Size != 0.0 ? ((AlignedPosition - AlignedMin) / Size) : 0.0;
}

double SEditorViewportDepthBar::FDepthSpace::RelativeToAlignedPosition(double RelativePosition) const
{
	return FMath::Lerp(AlignedMin, AlignedMax, RelativePosition);
}

double SEditorViewportDepthBar::FDepthSpace::RelativeToBoundsPosition(double RelativePosition) const
{
	const double Adjust = Origin.ProjectOnToNormal(Forward).Dot(Forward);
	if (bFlipped)
	{
		return FMath::Lerp(AlignedMax, AlignedMin, RelativePosition) + Adjust;
	}
	return FMath::Lerp(AlignedMin, AlignedMax, RelativePosition) + Adjust;
}

double SEditorViewportDepthBar::FDepthSpace::BoundsToRelativePosition(double BoundsPosition) const
{
	const double Adjusted = BoundsPosition - Origin.ProjectOnToNormal(Forward).Dot(Forward);
	if (bFlipped)
	{
		const double Size = AlignedMin - AlignedMax;
		return Size != 0.0 ? ((Adjusted - AlignedMax) / Size) : 0.0;
	}
	return AlignedToRelativePosition(Adjusted);
}

float SEditorViewportDepthBar::FBarPositions::WorldToBarPosition(const FVector& WorldPosition) const
{
	const double AxisPosition = DepthSpace.GetAlignedPosition(WorldPosition);
	const double RelativePosition = DepthSpace.AlignedToRelativePosition(AxisPosition);
	return RelativeToBarPosition(RelativePosition);
}

float SEditorViewportDepthBar::FBarPositions::RelativeToBarPosition(double RelativePosition) const
{
	return FMath::Clamp(1.0f - RelativePosition, 0.0f, 1.0f) * (BarMax - BarMin) + BarMin;
}

double SEditorViewportDepthBar::FBarPositions::BarToAlignedPosition(float BarPosition) const
{
	const float BarSize = BarMax - BarMin;
	const float RelativePosition = BarSize > 0.0f ? (1.0f - (BarPosition - BarMin) / BarSize) : 0.0f;
	return DepthSpace.RelativeToAlignedPosition(RelativePosition);
}

EVisibility SEditorViewportDepthBar::GetFarPlaneLabelVisibility() const
{
	return HoverTarget == EDragTarget::Far || HoverTarget == EDragTarget::Slice ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SEditorViewportDepthBar::GetNearPlaneLabelVisibility() const
{
	return HoverTarget == EDragTarget::Near || HoverTarget == EDragTarget::Slice ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SEditorViewportDepthBar::GetFarPlaneText() const
{
	if (TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
	{
		if (Client->IsOrtho())
		{
			if (const double* FarPlane = Client->GetOrthographicFarPlaneOverride().GetPtrOrNull())
			{
				FBox Bounds = Client->GetWorldBounds();
				FDepthSpace Space(Client->GetViewLocation(), Client->GetForwardVector(), Bounds);

				const float RelativePosition = Space.AlignedToRelativePosition(*FarPlane);
				const float WorldPosition = Space.RelativeToBoundsPosition(RelativePosition);	
			
				return FText::Format(LOCTEXT("OrthoFarPlaneFormat", "Far Plane: {0}"), UE::Editor::ViewportDepthBar::Private::GetDistanceDisplayText(WorldPosition));
			}
			return LOCTEXT("OrthoFarPlaneDefault", "Infinite Far Plane");
		}
	}
	return FText::GetEmpty();
}

FText SEditorViewportDepthBar::GetNearPlaneText() const
{
	if (TSharedPtr<FEditorViewportClient> Client = WeakClient.Pin())
	{
		if (Client->IsOrtho())
		{
			if (const double* NearPlane = Client->GetOrthographicNearPlaneOverride().GetPtrOrNull())
			{
				FBox Bounds = Client->GetWorldBounds();
				FDepthSpace Space(Client->GetViewLocation(), Client->GetForwardVector(), Bounds);

				const float RelativePosition = Space.AlignedToRelativePosition(*NearPlane);
				const float WorldPosition = Space.RelativeToBoundsPosition(RelativePosition);			

				return FText::Format(LOCTEXT("OrthoNearPlaneFormat", "Near Plane: {0}"), UE::Editor::ViewportDepthBar::Private::GetDistanceDisplayText(WorldPosition));
			}
			return LOCTEXT("OrthoNearPlaneDefault", "Infinite Near Plane");
		}
	}
	return FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
