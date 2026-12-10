// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Internationalization/Text.h"
#include "SubsonicActionEventViewCustomization.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SWidget;
class UScriptStruct;
struct FAssetData;
struct FSlateBrush;

namespace UE::Subsonic::Editor
{
	class SSubsonicSourceDropdown;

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
		const FSlateBrush* GetButtonIcon() const;
		FText GetButtonText() const;
		FText GetButtonToolTipText() const;
		FText GetSelectorSubtitle() const;
		FText GetSoundSubtitle() const;
		bool IsButtonTextDim() const;

		// Whether the action's mode is a ModeType or one of its subtypes, so the Selector entry is filled for every rule.
		bool IsSoundModeChosen(const UScriptStruct* ModeType) const;

		TSharedRef<SWidget> MakeSelectorPage();
		TSharedRef<SWidget> MakeSoundPage();
		TSharedRef<SWidget> MakeSourcePage();
		void OnSelectionChosen(const UScriptStruct* RuleType);
		void OnSoundPicked(const FAssetData& Asset);
		void ShowSelectorPage();
		void ShowSoundPage();

		FActionEventViewContext Context;
		TSharedPtr<SSubsonicSourceDropdown> Dropdown;
	};
} // namespace UE::Subsonic::Editor
