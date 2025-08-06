// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SPanel.h"
#include "SlotBase.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Layout/Children.h"

class FEditorViewportClient;

/**
 * A bar that allows for visualization and manipulation of a viewport's depth
 */
class SEditorViewportDepthBar : public SPanel
{
public:
	class FSlot : public TSlotBase<FSlot>
	{
	public:
	
		SLATE_SLOT_BEGIN_ARGS(FSlot, TSlotBase<FSlot>)
			/** Determines where in the bar the slot's contents appear. */
			SLATE_ATTRIBUTE(FBoxSphereBounds, Bounds)
		SLATE_SLOT_END_ARGS()
		
		void SetBounds(TAttribute<FBoxSphereBounds> InBounds)
		{
			Bounds = InBounds;
		}
		
		void Construct(const FChildren& SlotOwner, FSlotArguments&& InArgs)
		{
			TSlotBase<FSlot>::Construct(SlotOwner, MoveTemp(InArgs));
			Bounds = InArgs._Bounds;
		}
		
		const TAttribute<FBoxSphereBounds>& GetBounds() const { return Bounds; }
		
	protected:
		TAttribute<FBoxSphereBounds> Bounds;
	};

	static FSlot::FSlotArguments Slot()
	{
		return FSlot::FSlotArguments(MakeUnique<FSlot>());
	}

	SLATE_BEGIN_ARGS(SEditorViewportDepthBar)
	{}
		SLATE_ATTRIBUTE(TAttribute<FMargin>, Padding)
		
		SLATE_SLOT_ARGUMENT(SEditorViewportDepthBar::FSlot, Slots)
	SLATE_END_ARGS()
	
	using FScopedWidgetSlotArguments = TPanelChildren<FSlot>::FScopedWidgetSlotArguments;
	FScopedWidgetSlotArguments AddSlot()
	{
		return InsertSlot(INDEX_NONE);
	}

	FScopedWidgetSlotArguments InsertSlot(int32 Index = INDEX_NONE)
	{
		return FScopedWidgetSlotArguments(MakeUnique<FSlot>(), this->Children, Index);
	}
	
	UNREALED_API FSlot& GetSlot(int32 Index);
	UNREALED_API const FSlot& GetSlot(int32 Index) const;
	UNREALED_API void ClearChildren();
	
	SEditorViewportDepthBar()
		: Children(this)
		, Padding(FMargin(0.0f, 4.0f))
		, SliderMargin(4.0f)
		, SliderHeadMargin(2.0f)
		, SliderHeadHeight(3.0f)
	{}
	
	UNREALED_API void Construct(const FArguments& InArgs, const TSharedPtr<FEditorViewportClient>& Client);
	
	UNREALED_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	UNREALED_API virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
	UNREALED_API virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	
	UNREALED_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UNREALED_API virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UNREALED_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	UNREALED_API virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	
protected:
	UNREALED_API virtual FChildren* GetChildren() override;
	UNREALED_API virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	UNREALED_API virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	
private:
	struct FDepthSpace
	{
		FVector Origin;
		FVector Forward;
		
		double GetAxisPosition(const FVector& Position) const;
	};

	struct FBarPositions
	{
		FDepthSpace DepthSpace;
	
		double RealMax;
		double RealMin;
		
		float BarMin;
		float BarMax;
		
		float BarFarPlane;
		float BarNearPlane;
		
		float WorldToBarPosition(const FVector& WorldPosition) const;
		double AxisToRelativePosition(double AxisPosition) const;
		float RelativeToBarPosition(double RelativePosition) const;
		double BarToRealPosition(float BarPosition) const;
	};

	TOptional<FBarPositions> GetBarPositions(const FGeometry& InGeometry) const;
	
	FText GetTooltipText() const;
	static FText GetFarPlaneText(const TSharedPtr<FEditorViewportClient>& Client);
	static FText GetNearPlaneText(const TSharedPtr<FEditorViewportClient>& Client);
	
	FBox WorldBounds;
	TWeakPtr<FEditorViewportClient> WeakClient;
	
	TPanelChildren<FSlot> Children;
	
	enum class EDragTarget
	{
		None,
		Near,
		Far,
		Slice
	};
	EDragTarget HoverTarget = EDragTarget::None;
	EDragTarget DragTarget = EDragTarget::None;
	float DragOffset = 0.0f;
	
	TAttribute<FMargin> Padding;
	float SliderMargin;
	float SliderHeadMargin;
	float SliderHeadHeight;
	
	const FSlateBrush* BackgroundBrush = nullptr;
	const FSlateBrush* SliceBrush = nullptr;
	const FSlateBrush* HoveredSliceBrush = nullptr;
	const FSlateBrush* HoveredSliceTopBrush = nullptr;
	const FSlateBrush* HoveredSliceBottomBrush = nullptr;
};
