// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeUXPicker.h"

#include "Framework/Application/SlateApplication.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateTreeUXPicker"

namespace UE::UAF::StateTreeUX
{
void SStateTreeUXPicker::Construct(const FArguments& InArgs)
{
	Sections = InArgs._Sections;
	EmptyText = InArgs._EmptyText;
	AddMetadata(MakeShared<FTagMetaData>("UX.Picker"));

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(4.0f)
		[
			SNew(SBox)
			.MinDesiredWidth(200.0f)
			.MaxDesiredWidth(420.0f)
			.MaxDesiredHeight(440.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(6.0f, 2.0f, 6.0f, 6.0f)
				[
					SNew(STextBlock)
					.Visibility(InArgs._Title.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
					.Text(InArgs._Title)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.ColorAndOpacity(FStyle::Color("Text"))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 4.0f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("SearchHint", "Search..."))
					.OnTextChanged(this, &SStateTreeUXPicker::HandleSearchChanged)
					.OnTextCommitted(this, &SStateTreeUXPicker::HandleSearchCommitted)
					.OnKeyDownHandler(this, &SStateTreeUXPicker::HandleSearchKeyDown)
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SAssignNew(List, SScrollBox)
				]
			]
		]
	];
	Build();

	// The picker opens as a menu; the search box takes focus once it is on screen so typing filters straight away
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
	{
		FSlateApplication::Get().SetKeyboardFocus(SearchBox, EFocusCause::SetDirectly);
		return EActiveTimerReturnType::Stop;
	}));
}

void SStateTreeUXPicker::Build()
{
	// Built once; the filter only hides rows, so a row being clicked is never rebuilt under the pointer
	for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
	{
		const FPickerSection& Section = Sections[SectionIndex];
		if (Section.Entries.IsEmpty())
		{
			continue;
		}

		if (Section.bFooter)
		{
			List->AddSlot()
			.Padding(0.0f, 6.0f, 0.0f, 2.0f)
			[
				SNew(SBox)
				.HeightOverride(1.0f)
				[
					SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("RowSeparator"))
				]
			];
		}
		else
		{
			List->AddSlot()
			.Padding(6.0f, 8.0f, 6.0f, 3.0f)
			[
				SNew(STextBlock)
				.Visibility_Lambda([this, SectionIndex]() { return IsSectionShown(Sections[SectionIndex]) ? EVisibility::Visible : EVisibility::Collapsed; })
				.Text(Section.Heading.ToUpper())
				.Font(FStyle::Tracked(FCoreStyle::GetDefaultFontStyle("Bold", 7), 80))
				.ColorAndOpacity(FStyle::Color("PickerHeading"))
			];
		}
		for (int32 EntryIndex = 0; EntryIndex < Section.Entries.Num(); ++EntryIndex)
		{
			const FPickerEntry& Entry = Section.Entries[EntryIndex];
			const TSharedRef<TWeakPtr<SWidget>> RowHolder = MakeShared<TWeakPtr<SWidget>>();
			TSharedPtr<SButton> RowButton;
			List->AddSlot()
			[
				SAssignNew(RowButton, SButton)
				.Visibility_Lambda([this, SectionIndex, EntryIndex]()
				{
					const FPickerSection& EntrySection = Sections[SectionIndex];
					return EntrySection.bFooter || IsEntryShown(EntrySection.Entries[EntryIndex]) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ButtonStyle(&FStyle::PickerRowStyle())
				.ButtonColorAndOpacity_Lambda([this, SectionIndex, EntryIndex, RowHolder]()
				{
					// The row style is plain white; this tint is what shows, blue when hovered or reached with Up / Down
					const TSharedPtr<SWidget> Row = RowHolder->Pin();
					const bool bLit = IsHighlighted(SectionIndex, EntryIndex) || (Row.IsValid() && Row->IsHovered());
					return bLit ? FStyle::Color("PickerHover") : FLinearColor::Transparent;
				})
				.ContentPadding(FMargin(6.0f, 3.0f, 10.0f, 3.0f))
				.IsEnabled(Entry.bEnabled)
				.OnClicked_Lambda([this, SectionIndex, EntryIndex]()
				{
					Pick(Sections[SectionIndex].Entries[EntryIndex]);
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.WidthOverride(16.0f)
						.HAlign(HAlign_Left)
						[
							Entry.Icon.IsNone() ? SNullWidget::NullWidget : MakeIcon(Entry.Icon, 12.0f, Entry.IconColor)
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Text(Entry.Label)
						.ColorAndOpacity(Section.bFooter ? FStyle::Color("TextDim") : FStyle::Color("Text"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(8.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock).Text(Entry.Note).Font(FCoreStyle::GetDefaultFontStyle("Regular", 8)).ColorAndOpacity(FStyle::Color("TextFaint"))
					]
				]
			];
			*RowHolder = RowButton;
		}
	}

	List->AddSlot()
	.Padding(10.0f, 6.0f)
	[
		SNew(STextBlock)
		.Visibility_Lambda([this]() { return Sections.ContainsByPredicate([this](const FPickerSection& Section) { return IsSectionShown(Section); }) ? EVisibility::Collapsed : EVisibility::Visible; })
		.Text_Lambda([this]() { return Filter.IsEmpty() ? EmptyText : FText::Format(LOCTEXT("NoMatch", "Nothing matches \"{0}\"."), FText::FromString(Filter)); })
		.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
		.ColorAndOpacity(FStyle::Color("TextFaint"))
	];
}

bool SStateTreeUXPicker::IsEntryShown(const FPickerEntry& Entry) const
{
	return Filter.IsEmpty() || Entry.Label.ToString().Contains(Filter);
}

bool SStateTreeUXPicker::IsSectionShown(const FPickerSection& Section) const
{
	if (Section.bFooter)
	{
		return false;
	}
	return Section.Entries.ContainsByPredicate([this](const FPickerEntry& Entry) { return IsEntryShown(Entry); });
}

void SStateTreeUXPicker::Pick(const FPickerEntry& Entry)
{
	// Copy first: dismissing the menu destroys this widget and the entry with it
	const TFunction<void()> OnPicked = Entry.OnPicked;
	FSlateApplication::Get().DismissAllMenus();
	if (OnPicked)
	{
		OnPicked();
	}
}

void SStateTreeUXPicker::HandleSearchChanged(const FText& NewText)
{
	Filter = NewText.ToString().TrimStartAndEnd();
	Highlighted = TPair<int32, int32>(INDEX_NONE, INDEX_NONE);
}

TArray<TPair<int32, int32>> SStateTreeUXPicker::GetReachableEntries() const
{
	TArray<TPair<int32, int32>> Reachable;
	for (int32 SectionIndex = 0; SectionIndex < Sections.Num(); ++SectionIndex)
	{
		if (Sections[SectionIndex].bFooter)
		{
			continue;
		}
		for (int32 EntryIndex = 0; EntryIndex < Sections[SectionIndex].Entries.Num(); ++EntryIndex)
		{
			const FPickerEntry& Entry = Sections[SectionIndex].Entries[EntryIndex];
			if (Entry.bEnabled && IsEntryShown(Entry))
			{
				Reachable.Emplace(SectionIndex, EntryIndex);
			}
		}
	}
	return Reachable;
}

bool SStateTreeUXPicker::IsHighlighted(int32 SectionIndex, int32 EntryIndex) const
{
	return Highlighted.Key == SectionIndex && Highlighted.Value == EntryIndex;
}

FReply SStateTreeUXPicker::HandleSearchKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent)
{
	const bool bDown = KeyEvent.GetKey() == EKeys::Down;
	if (!bDown && KeyEvent.GetKey() != EKeys::Up)
	{
		return FReply::Unhandled();
	}
	const TArray<TPair<int32, int32>> Reachable = GetReachableEntries();
	if (Reachable.IsEmpty())
	{
		return FReply::Handled();
	}
	const int32 Current = Reachable.IndexOfByKey(Highlighted);
	const int32 Next = Current == INDEX_NONE ? (bDown ? 0 : Reachable.Num() - 1) : (Current + (bDown ? 1 : Reachable.Num() - 1)) % Reachable.Num();
	Highlighted = Reachable[Next];
	return FReply::Handled();
}

void SStateTreeUXPicker::HandleSearchCommitted(const FText& NewText, ETextCommit::Type CommitType)
{
	if (CommitType != ETextCommit::OnEnter)
	{
		return;
	}
	if (Sections.IsValidIndex(Highlighted.Key) && Sections[Highlighted.Key].Entries.IsValidIndex(Highlighted.Value))
	{
		Pick(Sections[Highlighted.Key].Entries[Highlighted.Value]);
		return;
	}
	for (const FPickerSection& Section : Sections)
	{
		if (Section.bFooter)
		{
			continue;
		}
		for (const FPickerEntry& Entry : Section.Entries)
		{
			if (Entry.bEnabled && (Filter.IsEmpty() || Entry.Label.ToString().Contains(Filter)))
			{
				Pick(Entry);
				return;
			}
		}
	}
}
}

#undef LOCTEXT_NAMESPACE
