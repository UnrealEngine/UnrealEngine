// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * search of the view, its text and its badges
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

		// Shows the search text and its error in the search box
		void ShowSearchText();

		TWeakPtr<FContentSourceSearch> Search;

		TSharedPtr<SContentSourceSearchBox> SearchBox;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceSearchPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
