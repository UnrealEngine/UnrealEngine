// Copyright Epic Games, Inc. All Rights Reserved.

#include "Overlay/SDraggableBox.h"

#include "Framework/Application/SlateApplication.h"
#include "Overlay/SDraggableBoxOverlay.h"
#include "Input/DragAndDrop.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"

namespace UE::ToolWidgets
{
namespace DraggableBoxDetail
{
/** A drag/drop operation used by SDraggableBox. */
class FDraggableBoxUIDragOperation : public FDragDropOperation
{
public:
	FDraggableBoxUIDragOperation(const TSharedRef<SDraggableBox> InDraggableBox,
		const SDraggableBox::FDragInfo& InDragInfo)
		: DraggableBoxWeak(InDraggableBox)
		, DragInfo(InDragInfo)
	{
	}

	virtual ~FDraggableBoxUIDragOperation() override = default;

	//~ Begin FDragDropOperation
	virtual void OnDragged(const FDragDropEvent& InDragDropEvent)
	{
		if (TSharedPtr<SDraggableBox> DraggableBox = DraggableBoxWeak.Pin())
		{
			DraggableBox->OnDragUpdate(InDragDropEvent, DragInfo, /* Dropped */ false);
		}
	}

	virtual void OnDrop(bool bDropWasHandled, const FPointerEvent& InMouseEvent)
	{
		if (TSharedPtr<SDraggableBox> DraggableBox = DraggableBoxWeak.Pin())
		{
			DraggableBox->OnDragUpdate(InMouseEvent, DragInfo, /* Dropped */ true);
		}
	}
	//~ End FDragDropOperation

protected:
	TWeakPtr<SDraggableBox> DraggableBoxWeak;
	SDraggableBox::FDragInfo DragInfo;
};
}

void SDraggableBox::Construct(const FArguments& InArgs, const TSharedRef<SDraggableBoxOverlay>& InDraggableOverlay)
{
	DraggableOverlayWeak = InDraggableOverlay;
	InnerWidget = InArgs._Content.Widget;
	IsDraggableAttr = InArgs._IsDraggable;
	DragOverridesCenterAlignmentAttr = InArgs._DragOverridesCenterAlignment;
	OnUserDraggedToNewPositionDelegate = InArgs._OnUserDraggedToNewPosition;

	ChildSlot
	[
		InArgs._Content.Widget
	];
}

void SDraggableBox::OnDragUpdate(const FPointerEvent& InMouseEvent, const FDragInfo& InDragInfo, bool bInDropped)
{
	const TSharedPtr<SDraggableBoxOverlay> DraggableOverlay = DraggableOverlayWeak.Pin();
	if (!DraggableOverlay.IsValid() || !IsDraggableAttr.Get())
	{
		return;
	}

	const FGeometry& MyGeometry = DraggableOverlay->GetTickSpaceGeometry();
	const FVector2f MouseOffset = (InMouseEvent.GetScreenSpacePosition() - InDragInfo.OriginalMousePosition)
		* (MyGeometry.GetLocalSize() / MyGeometry.GetAbsoluteSize());
	
	FVector2f NewAlignmentOffset = InDragInfo.OriginalAlignmentOffset;
	EHorizontalAlignment NewHorizontalAlignment = InDragInfo.OriginalHorizontalAlignment;
	EVerticalAlignment NewVerticalAlignment = InDragInfo.OriginalVerticalAlignment;
	
	// If we allow drag to override center alignment, compute the current centered alignment offset.
	FVector2f CenterOffset(0.f, 0.f);
	if (DragOverridesCenterAlignmentAttr.Get())
	{
		CenterOffset = GetCenterBoxAlignmentOffset();
	}

	switch (InDragInfo.OriginalHorizontalAlignment)
	{
	case EHorizontalAlignment::HAlign_Left:
		NewAlignmentOffset.X += MouseOffset.X;
		break;

	case EHorizontalAlignment::HAlign_Right:
		NewAlignmentOffset.X -= MouseOffset.X;
		break;
		
	case EHorizontalAlignment::HAlign_Center:
		if (DragOverridesCenterAlignmentAttr.Get())
		{
			NewAlignmentOffset.X = CenterOffset.X + MouseOffset.X;
			NewHorizontalAlignment = HAlign_Left;
		}
		break;

	default:
		// Do nothing
		break;
	}

	switch (InDragInfo.OriginalVerticalAlignment)
	{
	case EVerticalAlignment::VAlign_Top:
		NewAlignmentOffset.Y += MouseOffset.Y;
		break;

	case EVerticalAlignment::VAlign_Bottom:
		NewAlignmentOffset.Y -= MouseOffset.Y;
		break;
		
	case EVerticalAlignment::VAlign_Center:
		if (DragOverridesCenterAlignmentAttr.Get())
		{
			NewAlignmentOffset.Y = CenterOffset.Y + MouseOffset.Y;
			NewVerticalAlignment = VAlign_Top;
		}
		break;

	default:
		// Do nothing
		break;
	}

	DraggableOverlay->SetBoxHorizontalAlignment(NewHorizontalAlignment);
	DraggableOverlay->SetBoxVerticalAlignment(NewVerticalAlignment);
	DraggableOverlay->SetBoxAlignmentOffset(NewAlignmentOffset);

	if (bInDropped)
	{
		OnUserDraggedToNewPositionDelegate.ExecuteIfBound();
	}
}

FReply SDraggableBox::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	return FReply::Handled().DetectDrag(SharedThis(this), EKeys::LeftMouseButton);
}

FReply SDraggableBox::OnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const TSharedPtr<SDraggableBoxOverlay> DraggableOverlay = DraggableOverlayWeak.Pin();
	if (DraggableOverlay && IsDraggableAttr.Get())
	{
		const FDragInfo DragInfo
		{
			DraggableOverlay->GetBoxHorizontalAlignment(),
			DraggableOverlay->GetBoxVerticalAlignment(),
			DraggableOverlay->GetBoxAlignmentOffset(),
			InMouseEvent.GetScreenSpacePosition()
		};
		using namespace DraggableBoxDetail;
		const TSharedRef<FDraggableBoxUIDragOperation> DragDropOperation = MakeShared<FDraggableBoxUIDragOperation>(
			SharedThis(this), DragInfo
		);
		return FReply::Handled().BeginDragDrop(DragDropOperation);
	}
	return FReply::Unhandled();
}
	
FVector2f SDraggableBox::GetCenterBoxAlignmentOffset() const
{
	const TSharedPtr<SDraggableBoxOverlay> DraggableOverlay = DraggableOverlayWeak.Pin();
	if (!DraggableOverlay.IsValid() || !IsDraggableAttr.Get())
	{
		return FVector2f::ZeroVector;
	}
	
	const FGeometry& MyGeometry = DraggableOverlay->GetTickSpaceGeometry();
	const FVector2f MyGeometryScale = MyGeometry.GetLocalSize() / MyGeometry.GetAbsoluteSize();

	const FVector2f BoxSize = GetTickSpaceGeometry().GetAbsoluteSize();
	const FVector2f AvailableSpace = (MyGeometry.GetAbsoluteSize() - BoxSize);
	const FVector2f MidPoint = AvailableSpace * 0.5f * MyGeometryScale;
	if (!ensure(!MidPoint.ContainsNaN())) // Don't call this during construction because the geometry is not initialized, yet. 
	{
		return FVector2f::ZeroVector;
	}
	
	FVector2f CenterOffset;
	CenterOffset.X = FMath::Max(MidPoint.X, 0.f);
	CenterOffset.Y = FMath::Max(MidPoint.Y, 0.f);
	return CenterOffset;
}
}