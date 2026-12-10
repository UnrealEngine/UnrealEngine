// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFilterMenu.h"

#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "ToolMenuEntry.h"
#include "ToolMenuSection.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseFilterMenu"

namespace VerseContentBrowser
{
	// The state of the badge of a query in the search box, which the box of a menu entry shows
	enum class EFilterState : uint8
	{
		Off,
		Shows,
		Hides,
	};

	// Returns the text of the badge which hides the rows of Query, as the search box writes it
	static FString MakeHidingQuery(const FString& Query)
	{
		return TEXT("not(") + Query + TEXT(")");
	}

	// Returns the state of the badge of Query among Badges, the texts of the badges which are on
	static EFilterState FindFilterState(TConstArrayView<FString> Badges, const FString& Query)
	{
		const FString HidingQuery = MakeHidingQuery(Query);
		for (const FString& Badge : Badges)
		{
			if (Badge.Equals(Query, ESearchCase::IgnoreCase))
			{
				return EFilterState::Shows;
			}
			if (Badge.Equals(HidingQuery, ESearchCase::IgnoreCase))
			{
				return EFilterState::Hides;
			}
		}
		return EFilterState::Off;
	}

	// Gives the badge of Query the state after its current one, in the order of a click on an entry or on its box: off, then shows its
	// rows, then hides them
	static void SetNextFilterState(const FFilterMenuBadges& Badges, const FString& Query)
	{
		TArray<FString> NewBadges = Badges.Get();
		const EFilterState State = FindFilterState(NewBadges, Query);
		const FString HidingQuery = MakeHidingQuery(Query);
		NewBadges.RemoveAll([&Query, &HidingQuery](const FString& Badge)
		{
			return Badge.Equals(Query, ESearchCase::IgnoreCase) || Badge.Equals(HidingQuery, ESearchCase::IgnoreCase);
		});
		if (State == EFilterState::Off)
		{
			NewBadges.Add(Query);
		}
		else if (State == EFilterState::Shows)
		{
			NewBadges.Add(HidingQuery);
		}
		Badges.Set(NewBadges);
	}

	// Returns true for a character of a word of a query key, such as "access" in "<access>"
	static bool IsKeyWordChar(TCHAR Char)
	{
		return FChar::IsAlnum(Char) || Char == TEXT('_');
	}

	// Returns the label of Key, such as "<access>", with its symbols at SymbolOpacity of the color of the label, as the search box shows
	// them
	static TSharedRef<SWidget> MakeKeyLabel(const FString& Key, const FTextBlockStyle& TextStyle, float SymbolOpacity)
	{
		const TSharedRef<SHorizontalBox> Label = SNew(SHorizontalBox);
		int32 RunStart = 0;
		while (RunStart < Key.Len())
		{
			const bool bIsWord = IsKeyWordChar(Key[RunStart]);
			int32 RunEnd = RunStart + 1;
			while (RunEnd < Key.Len() && IsKeyWordChar(Key[RunEnd]) == bIsWord)
			{
				++RunEnd;
			}
			Label->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.TextStyle(&TextStyle)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.RenderOpacity(bIsWord ? 1.f : SymbolOpacity)
					.Text(FText::FromString(Key.Mid(RunStart, RunEnd - RunStart)))
				];
			RunStart = RunEnd;
		}
		return Label;
	}

	void AddFilterSubMenu(FToolMenuSection& Section, const FString& Key, const FText& ToolTip, const FNewToolMenuDelegate& MakeMenu)
	{
		const FTextBlockStyle& LabelStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("Menu.Label");
		// The search of the menu reads the first text block of an entry, so a hidden text block holds the whole label first. Else the
		// search finds "<" for "<access>", and not the word "access"
		const TSharedRef<SHorizontalBox> Label = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Visibility(EVisibility::Collapsed)
				.Text(FText::FromString(Key + TEXT(" :")))
			];
		// The symbols of a key, such as "<>" in "<access>", recede behind its words in each state of the entry, as the inherited
		// foreground of the entry turns white while its submenu shows
		constexpr float SymbolOpacity = 0.4f;
		Label->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				MakeKeyLabel(Key, LabelStyle, SymbolOpacity)
			];
		Label->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.TextStyle(&LabelStyle)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.RenderOpacity(SymbolOpacity)
				.Text(INVTEXT(" :"))
			];

		Section.AddSubMenu(
			Key.Len() < NAME_SIZE ? FName(*Key) : NAME_None,
			FToolUIActionChoice(),
			// The padding of the label of SMenuEntryBlock. The tooltip is on the label, as UToolMenus drops the tooltip of a submenu entry
			// with a widget
			SNew(SBox)
			.Padding(2.f, 0.f, 6.f, 0.f)
			.ToolTipText(ToolTip)
			[
				Label
			],
			MakeMenu);
	}

	void AddFilterMenuEntry(
		FToolMenuSection& Section,
		const FFilterMenuBadges& Badges,
		const FString& Key,
		const FString& Value,
		const FText& ToolTip,
		const FSlateIcon& Icon)
	{
		const FString Query = Key + TEXT(":") + Value;
		const FSlateBrush* CrossBrush = FAppStyle::GetBrush("Icons.X");
		// The box of a check box of a menu, with a check for Shows and a cross in place of the dash of Undetermined for Hides
		const TSharedRef<SWidget> StateBox = SNew(SCheckBox)
			.Style(&FAppStyle::Get().GetWidgetStyle<FCheckBoxStyle>("Menu.CheckBox"))
			.UndeterminedImage(CrossBrush)
			.UndeterminedHoveredImage(CrossBrush)
			.UndeterminedPressedImage(CrossBrush)
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("FilterStateBoxToolTip", "Show the rows of this filter, hide them, or neither"))
			.IsChecked_Lambda([Badges, Query]()
			{
				switch (FindFilterState(Badges.Get(), Query))
				{
				case EFilterState::Shows:
					return ECheckBoxState::Checked;
				case EFilterState::Hides:
					return ECheckBoxState::Undetermined;
				default:
					return ECheckBoxState::Unchecked;
				}
			})
			// The box goes to the next state of the badge, whatever new state the check box gives
			.OnCheckStateChanged_Lambda([Badges, Query](ECheckBoxState)
			{
				SetNextFilterState(Badges, Query);
			});

		// The icon area of SMenuEntryBlock
		const float MenuIconSize = FAppStyle::Get().GetFloat("Menu", ".MenuIconSize", 16.f);
		const FSlateBrush* IconBrush = Icon.GetOptionalIcon();
		const bool bHasIcon = IconBrush && IconBrush->GetResourceName() != NAME_None;
		const TSharedRef<SWidget> EntryContent = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				StateBox
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.f, 0.f, 6.f, 0.f)
			[
				SNew(SBox)
				.Visibility(bHasIcon ? EVisibility::Visible : EVisibility::Collapsed)
				.WidthOverride(MenuIconSize)
				.HeightOverride(MenuIconSize)
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Image(IconBrush)
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.Padding(2.f, 0.f, 6.f, 0.f)
			[
				// The value alone, as the submenu names the key. The search of the menu reads the first text block of an entry
				SNew(STextBlock)
				.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("Menu.Label"))
				.Text(FText::FromString(Value))
			];

		// An FName holds less than NAME_SIZE characters, and a value can have any length
		FToolMenuEntry Entry = FToolMenuEntry::InitMenuEntry(
			Query.Len() < NAME_SIZE ? FName(*Query) : NAME_None,
			// The entry goes to the next state as its box does, because the keyboard reaches the entry and not the box
			FUIAction(FExecuteAction::CreateLambda([Badges, Query]()
			{
				SetNextFilterState(Badges, Query);
			})),
			EntryContent);
		// The query, as the search box takes it, so the user can type the filter in place of the menu
		Entry.ToolTip = FText::Format(
			LOCTEXT("FilterMenuEntryToolTip", "{0}\nSearch box: {1}"),
			ToolTip,
			FText::FromString(Query));
		Section.AddEntry(MoveTemp(Entry));
	}
}

#undef LOCTEXT_NAMESPACE
