// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraBitmaskToggleRow.h"

#include "Styling/AppStyle.h"
#include "Styling/SegmentedControlStyle.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/Text/STextBlock.h"

void SNiagaraBitmaskToggleRow::Construct(const FArguments& InArgs)
{
	OnGetBitState = InArgs._OnGetBitState;
	OnBitChanged = InArgs._OnBitChanged;

	const FSegmentedControlStyle& SegmentedStyle = FAppStyle::Get().GetWidgetStyle<FSegmentedControlStyle>("SegmentedControl");
	const FTextBlockStyle& TextStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallButtonText");

	// Right padding is applied once by the border so it doesn't accumulate between buttons
	FMargin SlotPadding = SegmentedStyle.UniformPadding;
	SlotPadding.Right = 0.0f;
	TSharedRef<SUniformGridPanel> ButtonGrid = SNew(SUniformGridPanel).SlotPadding(SlotPadding);

	const int32 NumBits = InArgs._Bits.Num();
	for (int32 BitIndex = 0; BitIndex < NumBits; ++BitIndex)
	{
		const FBit& Bit = InArgs._Bits[BitIndex];
		const FCheckBoxStyle* CheckBoxStyle = &SegmentedStyle.ControlStyle;
		if (BitIndex == 0)
		{
			CheckBoxStyle = &SegmentedStyle.FirstControlStyle;
		}
		else if (BitIndex == NumBits - 1)
		{
			CheckBoxStyle = &SegmentedStyle.LastControlStyle;
		}

		ButtonGrid->AddSlot(BitIndex, 0)
		[
			SNew(SCheckBox)
			.Style(CheckBoxStyle)
			.HAlign(HAlign_Center)
			.ToolTipText(Bit.ToolTip)
			.IsChecked_Lambda([this, BitIndex]() { return OnGetBitState.IsBound() ? OnGetBitState.Execute(BitIndex) : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([this, BitIndex](ECheckBoxState NewState) { OnBitChanged.ExecuteIfBound(BitIndex, NewState == ECheckBoxState::Checked); })
			[
				SNew(STextBlock).TextStyle(&TextStyle).Text(Bit.Label)
			]
		];
	}

	ChildSlot
	[
		SNew(SBorder).BorderImage(&SegmentedStyle.BackgroundBrush).Padding(FMargin(0.0f, 0.0f, SegmentedStyle.UniformPadding.Right, 0.0f))
		[
			ButtonGrid
		]
	];
}
