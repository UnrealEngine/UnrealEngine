// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSequencerViewOptionsButton.h"

#include "Filters/Menus/SequencerViewOptionsMenu.h"
#include "Sequencer.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "SSequencerViewOptionsButton"

class FSequencer;

namespace UE::Sequencer
{
void SSequencerViewOptionsButton::Construct(const FArguments& InArgs)
{
	WeakSequencer = InArgs._Sequencer;
	ViewOptionsMenu = MakeShared<FSequencerViewOptionsMenu>();
	
	ChildSlot
	[
		SNew(SComboButton)
			.ContentPadding(2.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(LOCTEXT("ViewOptionsToolTip", "View Options"))
			.ComboButtonStyle(FAppStyle::Get(), TEXT("SimpleComboButtonWithIcon"))
			.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
			{
				return ViewOptionsMenu->CreateMenu(WeakSequencer);
			})
			.HasDownArrow(false)
			.ButtonContent()
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(FAppStyle::Get().GetBrush(TEXT("Icons.Settings")))
			]
	];
}
} // namespace UE::Sequencer

#undef LOCTEXT_NAMESPACE