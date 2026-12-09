// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SImSplitter.h"

#include "Misc/SlateIMSlotData.h"
#include "Widgets/Layout/SBox.h"

SLATE_IMPLEMENT_WIDGET(SImSplitter)

void SImSplitter::PrivateRegisterAttributes(FSlateAttributeInitializer&)
{
}

void SImSplitter::SetPhysicalHandleSize(float InHandleSize)
{
	// PhysicalSplitterHandleSize is the only knob we expose. HitDetectionSplitterHandleSize
	// stays at SSplitter's default so a HandleSize of 0 yields an invisible-but-draggable
	// handle, as documented on SlateIM::SplitterHandleSize.
	if (PhysicalSplitterHandleSize != InHandleSize)
	{
		PhysicalSplitterHandleSize = InHandleSize;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

int32 SImSplitter::GetNumChildren()
{
	return NumSlots();
}

FSlateIMChild SImSplitter::GetChild(int32 Index)
{
	if (Index >= 0 && Index < GetNumChildren())
	{
		TSharedRef<SWidget> Child = GetChildren()->GetChildAt(Index);

		if (Child->GetWidgetClass().GetWidgetType() == SBox::StaticWidgetClass().GetWidgetType())
		{
			TSharedRef<SBox> SlotBox = StaticCastSharedRef<SBox>(Child);
			Child = (SlotBox->GetChildren() && SlotBox->GetChildren()->Num() > 0) ? SlotBox->GetChildren()->GetChildAt(0) : SNullWidget::NullWidget;
		}

		return Child;
	}

	return nullptr;
}

void SImSplitter::RemoveUnusedChildren(int32 LastUsedChildIndex)
{
	for (int32 IndexToRemove = NumSlots() - 1; IndexToRemove > LastUsedChildIndex; --IndexToRemove)
	{
		RemoveAt(IndexToRemove);
	}
}

void SImSplitter::ApplyLiveSizeRule(int32 SlotIndex, SSplitter::ESizeRule SizeRule)
{
	if (IsValidSlotIndex(SlotIndex))
	{
		SlotAt(SlotIndex).SetSizingRule(SizeRule);
	}
}

void SImSplitter::ApplyLiveMinSize(int32 SlotIndex, float MinSize)
{
	if (IsValidSlotIndex(SlotIndex))
	{
		SlotAt(SlotIndex).SetMinSize(MinSize);
	}
}

void SImSplitter::UpdateChild(FSlateIMChild Child, int32 Index, const FSlateIMSlotData& AlignmentData)
{
	SSplitter::FSlot* Slot = nullptr;

	if (IsValidSlotIndex(Index))
	{
		Slot = &SlotAt(Index);
		// Per-frame splitter-knob updates go through ApplyLiveSizeRule / ApplyLiveMinSize
		// (called from SlateIM::SplitterSizeRule / SplitterChildMinSize). UpdateChild fires
		// here only when general alignment data changes
	}
	else
	{
		// Newly-created slot: this is the only point the requested size coefficient is
		// honored. Subsequent frames preserve the user's drag-adjusted SizeValue.
		AddSlot()
			.SizeRule(NextSizeRule)
			.Value(NextSizeCoefficient)
			.MinSize(NextChildMinSize)
			.Resizable(true)
			.Expose(Slot);
	}

	check(Slot);

	// Reset "next" values so a SplitterSizeCoefficient / SplitterChildMinSize / SplitterSizeRule
	// call cannot leak from one child to the next within the same frame.
	NextSizeCoefficient = 1.0f;
	NextChildMinSize = 0.0f;
	NextSizeRule = SSplitter::FractionOfParent;

	// Wrap the child in an SBox so general SlateIM slot alignment data (HAlign / VAlign /
	// Padding / Min/Max Width/Height) is honored. This mirrors SImStackBox / SImWrapBox.
	//
	// Clipping is forced to ClipToBounds because a splitter slot's height is fixed by its
	// fraction of the parent: when the slot's content exceeds that height (e.g. a long
	// history list in a panel the user has dragged smaller) it must NOT spill over into
	// the next slot. Callers that need scrolling for overflow can drop a BeginScrollBox
	// inside their child.
	if (Slot->GetWidget()->GetWidgetClass().GetWidgetType() != SBox::StaticWidgetClass().GetWidgetType())
	{
		(*Slot)
		[
			SNew(SBox)
			.Clipping(EWidgetClipping::ClipToBounds)
			.HAlign(AlignmentData.HorizontalAlignment)
			.VAlign(AlignmentData.VerticalAlignment)
			.Padding(AlignmentData.Padding)
			.MinDesiredWidth(AlignmentData.MinWidth > 0 ? AlignmentData.MinWidth : FOptionalSize())
			.MinDesiredHeight(AlignmentData.MinHeight > 0 ? AlignmentData.MinHeight : FOptionalSize())
			.MaxDesiredWidth(AlignmentData.MaxWidth > 0 ? AlignmentData.MaxWidth : FOptionalSize())
			.MaxDesiredHeight(AlignmentData.MaxHeight > 0 ? AlignmentData.MaxHeight : FOptionalSize())
			[
				Child.GetWidgetRef()
			]
		];
	}
	else
	{
		TSharedRef<SBox> SlotBox = StaticCastSharedRef<SBox>(Slot->GetWidget());
		SlotBox->SetClipping(EWidgetClipping::ClipToBounds);
		SlotBox->SetHAlign(AlignmentData.HorizontalAlignment);
		SlotBox->SetVAlign(AlignmentData.VerticalAlignment);
		SlotBox->SetPadding(AlignmentData.Padding);
		SlotBox->SetMinDesiredWidth(AlignmentData.MinWidth > 0 ? AlignmentData.MinWidth : FOptionalSize());
		SlotBox->SetMinDesiredHeight(AlignmentData.MinHeight > 0 ? AlignmentData.MinHeight : FOptionalSize());
		SlotBox->SetMaxDesiredWidth(AlignmentData.MaxWidth > 0 ? AlignmentData.MaxWidth : FOptionalSize());
		SlotBox->SetMaxDesiredHeight(AlignmentData.MaxHeight > 0 ? AlignmentData.MaxHeight : FOptionalSize());
		SlotBox->SetContent(Child.GetWidgetRef());
	}
}
