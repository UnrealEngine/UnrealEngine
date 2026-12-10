// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class SNavigableContentView;

namespace TedsContentBrowser::Private
{
	class FContentSourceSearch;
	class SContentSourceSearchBox;

	/**
	 * The search panel of SNavigableContentView, above the table viewer: the filter menu button and the search box, which show the
	 * search of the view, its text and its badges. The box shows only the badges which are on, and none while the Filters panel of
	 * the view shows them
	 */
	class SContentSourceSearchPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceSearchPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

		// SWidget
		virtual void OnFocusChanging(const FWeakWidgetPath& PreviousFocusPath, const FWidgetPath& NewWidgetPath, const FFocusEvent& InFocusEvent) override;
		// ~SWidget

	private:
		// The tests read the search box
		friend class ::FNavigableContentViewSpec;

		// Shows the badges of the search in the search box, with the color and the tooltip of the value of each query
		void ShowSearchBadges();

		// Turns off, or back on, the badge of the search shown at BoxBadgeIndex in the search box
		void ToggleBoxBadge(int32 BoxBadgeIndex);

		// Shows the search text and its error in the search box
		void ShowSearchText();

		TWeakPtr<FContentSourceSearch> Search;

		TWeakPtr<SNavigableContentView> View;

		// The index in the badges of the search of each badge of the search box
		TArray<int32> ShownBadgeIndices;

		TSharedPtr<SContentSourceSearchBox> SearchBox;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceSearchPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
