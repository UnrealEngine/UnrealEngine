// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FNavigableContentViewSpec;
class ITableRow;
class SNavigableContentView;
class STableViewBase;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace TedsContentBrowser::Private
{
	/**
	 * The Favorites list of SNavigableContentView, in the sources panel below the navigation tree. A click on a favorite folder goes
	 * to it, and a click on a favorite item goes to its folder and selects it in the table viewer. It lists the favorite rows of the
	 * view
	 */
	class SContentSourceFavoritesList final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceFavoritesList) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

	private:
		// The tests read the favorites and click them
		friend class ::FNavigableContentViewSpec;

		TSharedRef<ITableRow> MakeFavoriteRowWidget(UE::Editor::DataStorage::RowHandle Row, const TSharedRef<STableViewBase>& OwnerTable);

		// Goes to the selected favorite folders and to the folders of the selected favorite items, and selects those items in the
		// table viewer
		void OnFavoritesSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

		// Updates the selection after a change of the current folders or of the selection of the table viewer, unless the change
		// comes from a click in the list
		void OnViewChanged();

		// Keeps the selected favorite folders which are current folders, and selects the favorite items which the table viewer
		// has selected
		void UpdateFavoritesSelection();

		// Returns true if Row is a parent of one of the current folders, at any depth
		bool IsParentOfCurrentFolder(UE::Editor::DataStorage::RowHandle Row) const;

		// Fills ParentsOfCurrentFolders from the current folders of the view
		void UpdateParentsOfCurrentFolders();

		// Copies the favorite rows of the view into the list
		void OnFavoritesChanged();

		TWeakPtr<SNavigableContentView> View;

		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

		// The rows of the list, a copy of the favorite rows of the view
		TArray<UE::Editor::DataStorage::RowHandle> FavoriteRows;

		// The parents of the current folders, at any depth, which the border of each favorite row reads on each paint
		TSet<UE::Editor::DataStorage::RowHandle> ParentsOfCurrentFolders;

		TSharedPtr<SListView<UE::Editor::DataStorage::RowHandle>> FavoritesList;

		// True while a selection in the list changes the current folders and the table viewer, so the list keeps that selection
		bool bIsSelectingFromFavorites = false;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceFavoritesList>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
