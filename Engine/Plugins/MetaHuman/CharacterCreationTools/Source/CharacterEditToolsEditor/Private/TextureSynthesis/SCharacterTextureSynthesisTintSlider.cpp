// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesis/SCharacterTextureSynthesisTintSlider.h"

#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"

SCharacterTextureSynthesisTintSlider::SCharacterTextureSynthesisTintSlider()
{
	SetCanTick(false);
}

void SCharacterTextureSynthesisTintSlider::Construct(const FArguments& InArgs)
{
	SliceColors = InArgs._SliceColors;
	Slice = InArgs._Slice;
	OnSliceDragged = InArgs._OnSliceDragged;
	OnSliceCommitted = InArgs._OnSliceCommitted;
}

int32 SCharacterTextureSynthesisTintSlider::GetSliceAt(float InLocalX, float InWidth, int32 InNumSlices)
{
	if (InNumSlices <= 0 || InWidth <= 0.0f)
	{
		return INDEX_NONE;
	}
	return FMath::Clamp(FMath::FloorToInt32(InLocalX / InWidth * InNumSlices), 0, InNumSlices - 1);
}

float SCharacterTextureSynthesisTintSlider::GetSliceCenter(int32 InSlice, float InWidth, int32 InNumSlices)
{
	return InNumSlices > 0 ? (InSlice + 0.5f) * InWidth / InNumSlices : 0.0f;
}

FVector2D SCharacterTextureSynthesisTintSlider::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	// As high as the panel's numeric rows, and about five pixels per slice of the texture synthesis pickers (37 slices),
	// so a drag can reach every slice.
	return FVector2D(200.0, 20.0);
}

int32 SCharacterTextureSynthesisTintSlider::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const bool bEnabled = ShouldBeEnabled(bParentEnabled);
	const ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	const FVector4f CornerRadius(4.0f, 4.0f, 4.0f, 4.0f);

	// The empty bar, seen while there are no slices: as dark as the pickers' placeholder swatch, also when disabled.
	const FSlateBrush* Background = FAppStyle::Get().GetBrush("ColorPicker.RoundedSolidBackground");
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Background, ESlateDrawEffect::None,
		FLinearColor(0.08f, 0.08f, 0.08f) * InWidgetStyle.GetColorAndOpacityTint());
	++LayerId;

	// One stop per slice at the slice's center, so the color under the handle is the slice's; the ends hold the first and
	// last slice's color (MakeGradient extends them to the edges).
	const TConstArrayView<FLinearColor> Colors = GetColors();
	const int32 NumSlices = Colors.Num();
	if (NumSlices > 0)
	{
		TArray<FSlateGradientStop> Stops;
		Stops.Reserve(NumSlices);
		for (int32 Index = 0; Index < NumSlices; ++Index)
		{
			Stops.Emplace(FVector2f(GetSliceCenter(Index, Size.X, NumSlices), 0.0f), Colors[Index]);
		}
		if (NumSlices == 1)
		{
			Stops.Emplace(FVector2f(Size.X, 0.0f), Colors[0]);
		}
		// A vertical gradient orientation draws vertical bands: the color changes along X.
		FSlateDrawElement::MakeGradient(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), MoveTemp(Stops), Orient_Vertical, DrawEffects, CornerRadius);
		++LayerId;
	}

	// The handle: the color picker's selector on a dark outline, so it reads on light and dark slices.
	const TOptional<int32> Current = Slice.Get();
	if (NumSlices > 0 && Current.IsSet())
	{
		const float Center = GetSliceCenter(FMath::Clamp(Current.GetValue(), 0, NumSlices - 1), Size.X, NumSlices);
		constexpr float SelectorThickness = 3.0f;
		constexpr float OutlineThickness = 1.0f;
		const FVector2f OutlineSize(SelectorThickness + 2.0f * OutlineThickness, Size.Y);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(OutlineSize, FSlateLayoutTransform(FVector2f(Center - 0.5f * OutlineSize.X, 0.0f))),
			FAppStyle::Get().GetBrush("WhiteBrush"), DrawEffects, FLinearColor(0.0f, 0.0f, 0.0f, 0.7f) * InWidgetStyle.GetColorAndOpacityTint());
		++LayerId;
		const FSlateBrush* Selector = FAppStyle::Get().GetBrush("ColorPicker.SpinBoxSelectorVertical");
		const FVector2f SelectorSize(SelectorThickness, Size.Y - 2.0f * OutlineThickness);
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(SelectorSize, FSlateLayoutTransform(FVector2f(Center - 0.5f * SelectorThickness, OutlineThickness))),
			Selector, DrawEffects, Selector->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());
		++LayerId;
	}

	// The border of the panel's inputs: active while dragging, highlighted while hovered or focused.
	const FSlateBrush* Border = FAppStyle::Get().GetBrush(bDragging ? "ColorPicker.RoundedInputBorderActive"
		: (bEnabled && (IsHovered() || HasKeyboardFocus())) ? "ColorPicker.RoundedInputBorderHovered" : "ColorPicker.RoundedInputBorder");
	FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Border, DrawEffects,
		Border->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint());
	return LayerId;
}

void SCharacterTextureSynthesisTintSlider::DragTo(const FGeometry& InGeometry, const FVector2f& InScreenPosition)
{
	const int32 NewSlice = GetSliceAt(InGeometry.AbsoluteToLocal(InScreenPosition).X, InGeometry.GetLocalSize().X, GetColors().Num());
	if (NewSlice != INDEX_NONE && NewSlice != DragSlice)
	{
		DragSlice = NewSlice;
		bDragReported = true;
		OnSliceDragged.ExecuteIfBound(NewSlice);
	}
}

void SCharacterTextureSynthesisTintSlider::EndDrag()
{
	if (!bDragging)
	{
		return;
	}
	bDragging = false;
	Invalidate(EInvalidateWidgetReason::Paint);
	if (bDragReported)
	{
		bDragReported = false;
		OnSliceCommitted.ExecuteIfBound(DragSlice);
	}
}

FReply SCharacterTextureSynthesisTintSlider::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !IsEnabled() || GetColors().IsEmpty())
	{
		return FReply::Unhandled();
	}

	// A press on the current slice reports nothing, so a click without a move commits nothing.
	bDragging = true;
	bDragReported = false;
	DragSlice = Slice.Get().Get(INDEX_NONE);
	Invalidate(EInvalidateWidgetReason::Paint);
	DragTo(MyGeometry, MouseEvent.GetScreenSpacePosition());
	return FReply::Handled().CaptureMouse(SharedThis(this)).PreventThrottling();
}

FReply SCharacterTextureSynthesisTintSlider::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (!bDragging)
	{
		return FReply::Unhandled();
	}
	DragTo(MyGeometry, MouseEvent.GetScreenSpacePosition());
	return FReply::Handled();
}

FReply SCharacterTextureSynthesisTintSlider::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !bDragging)
	{
		return FReply::Unhandled();
	}
	// Ended here rather than in the capture loss the release causes, so the commit follows the release at once.
	EndDrag();
	return FReply::Handled().ReleaseMouseCapture();
}

void SCharacterTextureSynthesisTintSlider::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	// A capture taken away mid-drag (a window switch) commits where the drag was, as a release does.
	EndDrag();
	SLeafWidget::OnMouseCaptureLost(CaptureLostEvent);
}

bool SCharacterTextureSynthesisTintSlider::SupportsKeyboardFocus() const
{
	return true;
}

FReply SCharacterTextureSynthesisTintSlider::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	const int32 Step = InKeyEvent.GetKey() == EKeys::Left ? -1 : InKeyEvent.GetKey() == EKeys::Right ? 1 : 0;
	const int32 NumSlices = GetColors().Num();
	const TOptional<int32> Current = Slice.Get();
	if (Step == 0 || bDragging || !IsEnabled() || NumSlices <= 0 || !Current.IsSet())
	{
		return SLeafWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	const int32 NewSlice = FMath::Clamp(Current.GetValue() + Step, 0, NumSlices - 1);
	if (NewSlice != Current.GetValue())
	{
		OnSliceCommitted.ExecuteIfBound(NewSlice);
	}
	return FReply::Handled();
}
