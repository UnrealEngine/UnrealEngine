// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class SNavigableContentView;
class SSearchBox;

namespace TedsContentBrowser::Private
{
	class FContentSourceSearch;

	/** The search panel of SNavigableContentView, above the table viewer: the search box, which shows the search text of the view */
	class SContentSourceSearchPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceSearchPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

	private:
		// The tests read the search box
		friend class ::FNavigableContentViewSpec;

		// Shows the search text and its error in the search box
		void ShowSearchText();

		TWeakPtr<FContentSourceSearch> Search;

		TSharedPtr<SSearchBox> SearchBox;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceSearchPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
