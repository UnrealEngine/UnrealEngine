// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SComboButton;
class SWidget;
struct FAssetPickerConfig;
struct FSlateBrush;

namespace UE::Subsonic::Editor
{
	/**
	 * An input-styled drop-down naming an action's source, and a menu of pages: the root page OnGetRootPage builds, and
	 * pages it opens with ShowPage, each starting with a Back entry to the root. Pages are built when shown and dropped
	 * when the menu closes, so an asset picker exists only while its page shows.
	 */
	class SSubsonicSourceDropdown : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicSourceDropdown)
			: _IsReadOnly(false)
		{ }
			SLATE_ATTRIBUTE(const FSlateBrush*, Icon)
			SLATE_ATTRIBUTE(FText, Text)

			// Dim while the button names nothing, so a "None" placeholder reads as empty.
			SLATE_ATTRIBUTE(bool, IsTextDim)

			SLATE_ATTRIBUTE(FText, ButtonToolTipText)
			SLATE_ARGUMENT(bool, IsReadOnly)
			SLATE_EVENT(FOnGetContent, OnGetRootPage)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		void CloseMenu();

		// Replaces the open menu's page with Page, under a Back entry that returns to the root page.
		void ShowPage(const TSharedRef<SWidget>& Page);

		void ShowRootPage();

		// A small capitalized title over a divider, to start a root page.
		static TSharedRef<SWidget> MakeHeader(const FText& Title);

		// A two-line entry, a title over a dim subtitle, with a chevron when it opens a page. Filled while hovered and while
		// IsChecked holds, which marks the current choice.
		static TSharedRef<SWidget> MakeEntry(const FText& Title, const TAttribute<FText>& Subtitle, bool bOpensPage, const TAttribute<bool>& IsChecked, FSimpleDelegate OnClicked, const FText& ToolTipText = FText::GetEmpty());

		// Dim wrapped text explaining why a page offers nothing to pick.
		static TSharedRef<SWidget> MakeNote(const FText& Note);

		// A list asset picker sized for a page.
		static TSharedRef<SWidget> MakeAssetPicker(const FAssetPickerConfig& Config);

		static FSlateColor GetColor(FName Name);

	private:
		TSharedRef<SWidget> MakeMenu();
		void OnMenuOpenChanged(bool bIsOpen);

		FOnGetContent OnGetRootPage;
		TSharedPtr<SComboButton> ComboButton;
		TWeakPtr<SBox> MenuPageBox;
	};
} // namespace UE::Subsonic::Editor
