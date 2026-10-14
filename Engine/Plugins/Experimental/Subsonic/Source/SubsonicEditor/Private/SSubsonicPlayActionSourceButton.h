// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Styling/SlateColor.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SComboButton;
class SWidget;
class UScriptStruct;
struct FAssetData;
struct FSlateBrush;

namespace UE::Subsonic::Editor
{
	/**
	 * The Play Source row's sound drop-down, an input-styled button naming what the action plays (its sound, or its
	 * selection rule and wave count), and a panel listing Sound and Selector under a "Source" header, the current mode
	 * filled. Sound opens a page with an asset picker of plain waves and MetaSounds; Selector opens a page of the rules
	 * a selector picks its wave by. Every write goes through SSubsonicPlayActionCard, so each is one undo entry.
	 */
	class SSubsonicPlayActionSourceButton : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicPlayActionSourceButton) { }
			SLATE_ARGUMENT(FActionEventViewContext, Context)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		enum class EMenuPage : uint8
		{
			Source,
			Sound,
			Selector
		};

		void CloseMenu();
		const FSlateBrush* GetButtonIcon() const;
		FText GetButtonText() const;
		FSlateColor GetButtonTextColor() const;
		FText GetButtonToolTipText() const;
		FText GetSelectorSubtitle() const;
		FText GetSoundSubtitle() const;

		// Whether the action's mode is a ModeType or one of its subtypes, so the Selector entry is filled for every rule.
		bool IsSoundModeChosen(const UScriptStruct* ModeType) const;

		TSharedRef<SWidget> MakeMenu();
		TSharedRef<SWidget> MakeMenuPage(EMenuPage Page);
		TSharedRef<SWidget> MakeSelectorPage();
		TSharedRef<SWidget> MakeSoundPage();
		TSharedRef<SWidget> MakeSourcePage();
		void OnMenuOpenChanged(bool bIsOpen);
		void OnSelectionChosen(const UScriptStruct* RuleType);
		void OnSoundPicked(const FAssetData& Asset);
		void ShowMenuPage(EMenuPage Page);

		FActionEventViewContext Context;
		TSharedPtr<SComboButton> ComboButton;

		// Holds the open menu's page, built when shown and emptied when the menu closes, so the asset picker exists only
		// while its page shows.
		TWeakPtr<SBox> MenuPageBox;
	};
} // namespace UE::Subsonic::Editor
