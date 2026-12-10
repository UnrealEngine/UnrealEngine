// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SNavigableContentView;

namespace TedsContentBrowser::Private
{
	class SContentSourceNavigationBar;
	struct FNavigationBarComboOption;

	/**
	 * The navigation bar of SNavigableContentView, above the search panel: the breadcrumb of the current folder, which a text box
	 * with its path replaces on a click on its empty part, Ctrl+L or F4, as the navigation bar of SContentBrowser
	 */
	class SContentSourceNavigationBarPanel final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceNavigationBarPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

	private:
		// Returns the paths of the navigable child rows of the path before the last '/' of Text which start with Text
		TArray<FNavigationBarComboOption> GetPathSuggestions(const FString& Text) const;

		// Returns the paths of the folders of the navigation history, the latest first, for the drop-down of the navigation bar
		TArray<FNavigationBarComboOption> GetRecentPaths() const;

		// Returns the menu of the arrow after the crumb at Path, with the navigable child rows of the row at Path
		TSharedRef<SWidget> MakeCrumbMenu(const FString& Path) const;

		// Rebuilds the breadcrumb from the current path of the view, one crumb per row
		void RebuildBreadcrumbs();

		void StartEditingPath();

		TWeakPtr<SNavigableContentView> View;

		TSharedPtr<SContentSourceNavigationBar> NavigationBar;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceNavigationBarPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
