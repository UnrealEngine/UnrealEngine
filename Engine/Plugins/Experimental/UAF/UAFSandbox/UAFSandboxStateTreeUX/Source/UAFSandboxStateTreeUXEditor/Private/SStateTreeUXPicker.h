// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Function.h"
#include "Widgets/SCompoundWidget.h"

class SScrollBox;
class SSearchBox;

namespace UE::UAF::StateTreeUX
{
	struct FPickerEntry
	{
		FText Label;
		FText Note;
		TFunction<void()> OnPicked;
		bool bEnabled = true;

		/** Optional glyph from the plugin's icon set, drawn in a 16px column before the label. */
		FName Icon;
		FLinearColor IconColor = FLinearColor::White;
	};

	struct FPickerSection
	{
		FText Heading;
		TArray<FPickerEntry> Entries;

		/** Footer rows ("Manage in the Variables tab") sit under a line and show whatever the filter. */
		bool bFooter = false;
	};

	/**
	 * A pop-up list with a search box that has focus as soon as it opens, for pickers too long to scan (a tree can
	 * see hundreds of variables). Typing filters every section at once; Enter takes the first match.
	 */
	class SStateTreeUXPicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateTreeUXPicker) {}
			SLATE_ARGUMENT(TArray<FPickerSection>, Sections)

			/** The head row naming what is being picked ("Add a condition"). */
			SLATE_ARGUMENT(FText, Title)

			/** Shown when nothing at all can be picked. */
			SLATE_ARGUMENT(FText, EmptyText)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		void Build();
		bool IsEntryShown(const FPickerEntry& Entry) const;
		bool IsSectionShown(const FPickerSection& Section) const;
		void Pick(const FPickerEntry& Entry);
		void HandleSearchChanged(const FText& NewText);
		void HandleSearchCommitted(const FText& NewText, ETextCommit::Type CommitType);
		FReply HandleSearchKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent);

		/** The rows a key can reach now: shown by the filter, enabled, not footer rows. Section and entry index pairs. */
		TArray<TPair<int32, int32>> GetReachableEntries() const;
		bool IsHighlighted(int32 SectionIndex, int32 EntryIndex) const;

		TArray<FPickerSection> Sections;
		FText EmptyText;
		FString Filter;

		/** The row Up / Down moved to; none until a key is pressed. */
		TPair<int32, int32> Highlighted = TPair<int32, int32>(INDEX_NONE, INDEX_NONE);
		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<SScrollBox> List;
	};
}
