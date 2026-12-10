// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class SNavigableContentView;
class SVerticalBox;

namespace TedsContentBrowser::Private
{
	class FContentSourceSearch;

	/**
	 * The Filters panel of SNavigableContentView, as the vertical filter list of SContentBrowser: the pinned queries of the view, then
	 * the other badges of the search, each on or off. While it shows, the search box shows no badge
	 */
	class SContentSourceFiltersPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceFiltersPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

		/** Returns the query of each filter of the panel, in its order: the pinned queries, then the other badges of the search */
		TArray<FString> GetFilterQueries() const;

	private:
		friend class ::FNavigableContentViewSpec;

		void RebuildFilters();

		TSharedRef<SWidget> MakeFilterRow(const FString& Query);

		/** Click: turns the filter on or off. Ctrl+click: only this filter. Alt+click: shows or hides its items */
		void OnFilterClicked(const FString& Query);

		/** Turns the filter of Query on, adding its badge when the search has none */
		void TurnOnFilter(const FString& Query);

		void ToggleFilter(const FString& Query);

		void InvertFilter(const FString& Query);

		/** Turns the other filters off and this one on */
		void ShowOnlyFilter(const FString& Query);

		void TurnOffAllFilters();

		TSharedPtr<SWidget> MakeFilterContextMenu(const FString& Query);

		TWeakPtr<SNavigableContentView> View;
		TWeakPtr<FContentSourceSearch> Search;
		TSharedPtr<SVerticalBox> FilterList;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceFiltersPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
