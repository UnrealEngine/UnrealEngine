// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/RotatedBox.h"

#include "Layout/ArrangedChildren.h"

namespace UE::Editor::DataStorage::NavigationContext
{

SRotatedBox::SRotatedBox()
	: ChildSlot(this)
{
	SetCanTick(false);
	bCanSupportFocus = false;
}

SRotatedBox::~SRotatedBox() = default;

void SRotatedBox::Construct(const FArguments& InArgs)
{
	Direction = InArgs._Direction;
	Padding = InArgs._Padding;

	ChildSlot
	[
		InArgs._Content.Widget
	];
}

void SRotatedBox::SetContent(const TSharedRef<SWidget>& InContent)
{
	ChildSlot
	[
		InContent
	];
}

void SRotatedBox::SetDirection(ERotatedBoxDirection InDirection)
{
	if (Direction != InDirection)
	{
		Direction = InDirection;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SRotatedBox::SetPadding(const FMargin& InPadding)
{
	if (Padding != InPadding)
	{
		Padding = InPadding;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SRotatedBox::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	const TSharedRef<SWidget> Child = ChildSlot.GetWidget();
	const EVisibility ChildVisibility = Child->GetVisibility();
	if (!ArrangedChildren.Accepts(ChildVisibility))
	{
		return;
	}

	const FVector2f LocalSize = AllottedGeometry.GetLocalSize();
	const bool bIsClockwise = Direction == ERotatedBoxDirection::Clockwise;

	// The content is laid out in its own unrotated frame, which is then turned about its origin. The origin is placed
	// at the corner that keeps the turned frame inside this widget's bounds.
	const FVector2f FrameSize(LocalSize.Y, LocalSize.X);
	const FVector2f FrameOrigin = bIsClockwise ? FVector2f(LocalSize.X, 0.0f) : FVector2f(0.0f, LocalSize.Y);
	const float FrameAngle = (bIsClockwise ? 0.5f : -0.5f) * UE_PI;

	// Rotation is applied through the arranged geometry rather than the child's render transform, so content can be
	// swapped freely and keeps any render transform of its own.
	const FGeometry FrameGeometry = AllottedGeometry.MakeChild(
		FrameSize,
		FSlateLayoutTransform(FrameOrigin),
		FSlateRenderTransform(TQuat2<float>(FrameAngle)),
		FVector2f::ZeroVector);

	const FVector2f ContentSize(
		FMath::Max(0.0f, FrameSize.X - Padding.GetTotalSpaceAlong<Orient_Horizontal>()),
		FMath::Max(0.0f, FrameSize.Y - Padding.GetTotalSpaceAlong<Orient_Vertical>()));

	FGeometry ContentGeometry = FrameGeometry.MakeChild(ContentSize, FSlateLayoutTransform(FVector2f(Padding.Left, Padding.Top)));

	const TOptional<FSlateRenderTransform> ChildRenderTransform = Child->GetRenderTransformWithRespectToFlowDirection();
	if (ChildRenderTransform.IsSet())
	{
		ContentGeometry = ContentGeometry.MakeChild(ChildRenderTransform.GetValue(), Child->GetRenderTransformPivotWithRespectToFlowDirection());
	}

	ArrangedChildren.AddWidget(ChildVisibility, FArrangedWidget(Child, ContentGeometry));
}

FChildren* SRotatedBox::GetChildren()
{
	return &ChildSlot;
}

FVector2D SRotatedBox::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const TSharedRef<SWidget> Child = ChildSlot.GetWidget();
	if (Child->GetVisibility() == EVisibility::Collapsed)
	{
		return FVector2D::ZeroVector;
	}

	const FVector2f FrameSize = FVector2f(Child->GetDesiredSize()) + FVector2f(Padding.GetDesiredSize());
	return FVector2D(FrameSize.Y, FrameSize.X);
}

} // namespace UE::Editor::DataStorage::NavigationContext
