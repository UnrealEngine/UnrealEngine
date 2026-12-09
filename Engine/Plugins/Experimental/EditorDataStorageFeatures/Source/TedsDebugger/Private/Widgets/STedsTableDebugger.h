// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/CommonTypes.h"
#include "HierarchyViewerIntefaces.h"
#include "ITedsTableViewer.h"
#include "TedsQueryNode.h"
#include "TedsQueryStackInterfaces.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class ITableRow;
class SBox;
class SDockTab;
class STableViewBase;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class IUiProvider;
	class STedsSearchBox;
}

namespace UE::Editor::DataStorage::Debug
{
	class FTableContentWindow;
	class STableInfoCard;

	class STableDebuggerTab final : public SCompoundWidget
	{
	public:

		SLATE_BEGIN_ARGS(STableDebuggerTab)
		{}
		SLATE_END_ARGS()

		/** The tab is needed because a status bar is owned by the tab it sits in. */
		void Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& ParentTab);

	private:
		/** A selected table, paired with the mirrored row it came from so its live columns stay reachable. */
		struct FSelectedTable
		{
			TableHandle Table = InvalidTableHandle;
			RowHandle MirrorRow = InvalidRowHandle;
		};
		using FCardItem = TSharedPtr<FSelectedTable>;

		void OnTableSelected(RowHandle MirrorRow, ESelectInfo::Type SelectInfo);
		/** The table a mirror row describes, or an invalid handle for a row that is gone or isn't one of them. */
		TableHandle ResolveTable(RowHandle MirrorRow) const;
		ECheckBoxState IsShowingHierarchy() const;
		void OnShowHierarchyChanged(ECheckBoxState NewState);
		ECheckBoxState IsShowingCardsBeside() const;
		void OnShowCardsBesideChanged(ECheckBoxState NewState);

		TSharedRef<SWidget> CreateStatusBar(const TSharedRef<SDockTab>& ParentTab);
		TSharedRef<SWidget> CreateTableViewer();
		void RebuildTableViewer();
		TSharedRef<SWidget> CreateCardPanel();
		/** The whole panel, so the first selected table's card always shows in full and only scrolls when it can't fit at all. */
		float GetComparedCardMaxHeight() const;
		void RebuildCards();
		/** Reuses the table's card when it already has one, so scrolling it back into view does not build it again. */
		TSharedRef<ITableRow> OnGenerateCardRow(FCardItem Item, const TSharedRef<STableViewBase>& OwnerTable);
		/** Arranges the viewer and the cards, which is a different splitter depending on where the cards sit. */
		void RebuildLayout();

		const FMargin CardPadding = FMargin(2.0f);
		bool bShowHierarchy = true;
		bool bShowCardsBeside = false;
		TSharedPtr<SBox> LayoutContainer;
		TSharedPtr<SWidget> TableViewerPanel;
		TSharedPtr<SWidget> CardPanel;
		TSharedPtr<SBox> TableViewerContainer;
		TSharedPtr<ITableViewer> TableViewer;
		TSharedPtr<FHierarchyViewerData> TableHierarchy;
		TSharedPtr<QueryStack::FQueryNode> TableQuery;
		TSharedPtr<QueryStack::IRowNode> TableRows;
		TSharedPtr<STedsSearchBox> SearchBox;
		// Kept in click order, because the first table is what the others are compared against and Slate's selection is a set.
		TArray<FSelectedTable> SelectedTables;
		TSharedPtr<SBox> ComparedCardBox;
		/** Every selected table after the first, listed so that only the cards in view are built. */
		TArray<FCardItem> CardItems;
		TSharedPtr<SListView<FCardItem>> CardList;
		/** The cards built so far, kept until their table is deselected or the table they are read against changes. */
		TMap<TableHandle, TSharedPtr<STableInfoCard>> CardCache;
		TableHandle CardsComparedTable = InvalidTableHandle;
		TSharedPtr<FTableContentWindow> ContentWindow;
		ICoreProvider* Storage = nullptr;
		IUiProvider* UiProvider = nullptr;
	};
}
