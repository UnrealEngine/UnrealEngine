// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SContentSourceFavoritesList.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "ContentBrowserItemWidgetFactory.h"
#include "ContentBrowserItemWidgets.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "SNavigableContentView.h"
#include "Styling/AppStyle.h"
#include "TedsTableViewerUtils.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/STableRow.h"

namespace TedsContentBrowser::Private
{
	// The drag of a favorite, which a drop on another favorite moves above or below it
	class FFavoriteDragDropOp final : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FFavoriteDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FFavoriteDragDropOp> New(UE::Editor::DataStorage::RowHandle InRow, const FText& Label)
		{
			TSharedRef<FFavoriteDragDropOp> Operation = MakeShared<FFavoriteDragDropOp>();
			Operation->Row = InRow;
			Operation->DefaultHoverText = Label;
			Operation->CurrentHoverText = Label;
			Operation->Construct();
			return Operation;
		}

		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
	};

	/**
	 * A row of the Favorites list. A current folder which the list does not select shows with the inactive selection brush, and a
	 * parent of a current folder with the highlight brush, so the user can tell the folder they are in from the selected favorites
	 */
	class SFavoriteRow final : public STableRow<UE::Editor::DataStorage::RowHandle>
	{
	public:
		// Takes the dropped favorite, and true to move it below this favorite
		DECLARE_DELEGATE_TwoParams(FOnFavoriteDropped, UE::Editor::DataStorage::RowHandle, bool);

		SLATE_BEGIN_ARGS(SFavoriteRow) {}
			SLATE_ATTRIBUTE(bool, IsCurrentFolder)
			SLATE_ATTRIBUTE(bool, IsParentOfCurrentFolder)
			// The text of the dragged favorite
			SLATE_ARGUMENT(FText, DragLabel)
			SLATE_EVENT(FOnFavoriteDropped, OnFavoriteDropped)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, UE::Editor::DataStorage::RowHandle InRow)
		{
			Row = InRow;
			IsCurrentFolder = InArgs._IsCurrentFolder;
			IsParentOfCurrentFolder = InArgs._IsParentOfCurrentFolder;
			DragLabel = InArgs._DragLabel;
			OnFavoriteDropped = InArgs._OnFavoriteDropped;
			STableRow<UE::Editor::DataStorage::RowHandle>::Construct(
				STableRow<UE::Editor::DataStorage::RowHandle>::FArguments()
				.OnDragDetected(this, &SFavoriteRow::HandleDragDetected)
				.OnCanAcceptDrop(this, &SFavoriteRow::HandleCanAcceptDrop)
				.OnAcceptDrop(this, &SFavoriteRow::HandleAcceptDrop),
				InOwnerTable);
			SetForegroundColor(TAttribute<FSlateColor>::CreateSP(this, &SFavoriteRow::GetForeground));
		}

	protected:
		// The brushes of STableRow::GetBorder for a selected row and for a highlighted row
		virtual const FSlateBrush* GetBorder() const override
		{
			const TSharedPtr<ITypedTableView<UE::Editor::DataStorage::RowHandle>> OwnerTable = OwnerTablePtr.Pin();
			if (!OwnerTable || IsSelected())
			{
				return STableRow<UE::Editor::DataStorage::RowHandle>::GetBorder();
			}
			const bool bIsActive = OwnerTable->AsWidget()->HasKeyboardFocus();
			if (IsCurrentFolder.Get())
			{
				// The inactive selection brush beside an active selection, and the highlight beside an inactive selection
				if (bIsActive || !IsAnyFavoriteSelected())
				{
					return IsHovered() ? &Style->InactiveHoveredBrush : &Style->InactiveBrush;
				}
				if (!IsHovered())
				{
					return &Style->InactiveHighlightedBrush;
				}
			}
			else if (IsParentOfCurrentFolder.Get() && !IsHovered())
			{
				return bIsActive ? &Style->ActiveHighlightedBrush : &Style->InactiveHighlightedBrush;
			}
			return STableRow<UE::Editor::DataStorage::RowHandle>::GetBorder();
		}

		// The drop line above or below this favorite while a dragged favorite is over it
		virtual int32 OnPaintDropIndicator(
			EItemDropZone InItemDropZone,
			const FPaintArgs& Args,
			const FGeometry& AllottedGeometry,
			const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements,
			int32 LayerId,
			const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			return PaintDropLine(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, /*bBelow=*/ InItemDropZone == EItemDropZone::BelowItem);
		}

	private:
		FReply HandleDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
		{
			return FReply::Handled().BeginDragDrop(FFavoriteDragDropOp::New(Row, DragLabel));
		}

		// The upper half of the favorite drops above it and the lower half below it, as a line of the details panel. STableRow
		// gives the middle of a row as a drop onto it, which a list of favorites has no use for
		TOptional<EItemDropZone> HandleCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone, UE::Editor::DataStorage::RowHandle)
		{
			const TSharedPtr<FFavoriteDragDropOp> Operation = DragDropEvent.GetOperationAs<FFavoriteDragDropOp>();
			if (!Operation || Operation->Row == Row)
			{
				return {};
			}
			const FGeometry& RowGeometry = GetTickSpaceGeometry();
			const float LocalY = RowGeometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
			return (LocalY < RowGeometry.GetLocalSize().Y / 2.f) ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
		}

		FReply HandleAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, UE::Editor::DataStorage::RowHandle)
		{
			const TSharedPtr<FFavoriteDragDropOp> Operation = DragDropEvent.GetOperationAs<FFavoriteDragDropOp>();
			if (!Operation)
			{
				return FReply::Unhandled();
			}
			OnFavoriteDropped.ExecuteIfBound(Operation->Row, /*bBelow=*/ DropZone == EItemDropZone::BelowItem);
			return FReply::Handled();
		}

		// The text color of a selected row for a current folder while no favorite is selected, as the navigation tree shows it
		FSlateColor GetForeground() const
		{
			if (!IsSelected() && IsCurrentFolder.Get() && !IsAnyFavoriteSelected())
			{
				return Style->SelectedTextColor;
			}
			return GetForegroundBasedOnSelection();
		}

		bool IsAnyFavoriteSelected() const
		{
			const TSharedPtr<ITypedTableView<UE::Editor::DataStorage::RowHandle>> OwnerTable = OwnerTablePtr.Pin();
			return OwnerTable && OwnerTable->Private_GetNumSelectedItems() > 0;
		}

		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;

		TAttribute<bool> IsCurrentFolder;
		TAttribute<bool> IsParentOfCurrentFolder;

		FText DragLabel;

		FOnFavoriteDropped OnFavoriteDropped;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SFavoriteRow>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
	void SContentSourceFavoritesList::Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView)
	{
		using namespace UE::Editor::DataStorage;

		View = InView;
		Storage = &InView->GetStorage();
		InView->OnSelectionChanged.AddSP(this, &SContentSourceFavoritesList::OnViewChanged);
		InView->OnCurrentFoldersChanged.AddSP(this, &SContentSourceFavoritesList::OnViewChanged);
		InView->OnCurrentFoldersChanged.AddSP(this, &SContentSourceFavoritesList::UpdateParentsOfCurrentFolders);
		// A move of a folder changes the parents of the current folders, which stay
		InView->OnNavigationTreeChanged.AddSP(this, &SContentSourceFavoritesList::UpdateParentsOfCurrentFolders);
		UpdateParentsOfCurrentFolders();
		InView->OnFavoritesChanged.AddSP(this, &SContentSourceFavoritesList::OnFavoritesChanged);
		// Builds the icons again, as a content source can turn a folder into an item in place
		InView->OnItemsChanged.AddSPLambda(this, [this](TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems)
		{
			if (FavoritesList && IsAnyRowChanged(ChangedItems, FavoriteRows))
			{
				FavoritesList->RebuildList();
			}
		});

		FavoriteRows = InView->GetFavoriteRows();
		ChildSlot
		[
			SAssignNew(FavoritesList, SListView<RowHandle>)
			.ListItemsSource(&FavoriteRows)
			.SelectionMode(ESelectionMode::Multi)
			.OnGenerateRow(this, &SContentSourceFavoritesList::MakeFavoriteRowWidget)
			.OnSelectionChanged(this, &SContentSourceFavoritesList::OnFavoritesSelectionChanged)
			.OnContextMenuOpening_Lambda([this]() -> TSharedPtr<SWidget>
			{
				const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
				return PinnedView ? PinnedView->MakeItemContextMenu(FavoritesList->GetSelectedItems()) : nullptr;
			})
		];
	}

	TSharedRef<ITableRow> SContentSourceFavoritesList::MakeFavoriteRowWidget(UE::Editor::DataStorage::RowHandle Row, const TSharedRef<STableViewBase>& OwnerTable)
	{
		using namespace UE::Editor::DataStorage;

		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		const bool bIsNavigable = PinnedView && PinnedView->IsNavigableRow(Row);
		// The label of the row from the label purpose, as the navigation tree shows it. No table viewer holds the Favorites list, so
		// the label has no parent widget row and no search text to highlight
		IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);
		const TSharedPtr<SWidget> Label = !StorageUi ? nullptr : ConstructItemLabelWidget(
			*Storage,
			*StorageUi,
			Row,
			InvalidRowHandle,
			FItemLabelLook{ .Font = FAppStyle::GetFontStyle("NormalFont") });
		const TSharedRef<STableRow<RowHandle>> TableRow = SNew(SFavoriteRow, OwnerTable, Row)
			.DragLabel(PinnedView ? FText::FromString(PinnedView->GetItemName(Row)) : FText::GetEmpty())
			.OnFavoriteDropped_Lambda([this, Row](RowHandle DroppedRow, bool bBelow)
			{
				if (const TSharedPtr<SNavigableContentView> PinnedView = View.Pin())
				{
					PinnedView->MoveFavorite(DroppedRow, Row, bBelow);
				}
			})
			.IsCurrentFolder_Lambda([this, Row]()
			{
				const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
				return PinnedView && PinnedView->GetCurrentFolders().Contains(Row);
			})
			.IsParentOfCurrentFolder_Lambda([this, Row]()
			{
				return IsParentOfCurrentFolder(Row);
			});
		// The icon of the Name cell of the List view, the file icon of the content source for an item
		const TSharedRef<SWidget> Icon = StorageUi
			? ConstructItemIconWidget(*Storage, *StorageUi, Row, bIsNavigable, PinnedView ? PinnedView->GetNavigableRowColor() : FSlateColor::UseForeground())
			: UE::Editor::ContentBrowser::MakeFileIconWidget(FSlateColor::UseForeground());
		TableRow->SetContent(
			// The minimum height of the rows of the navigation tree (STedsTableViewerRow), so both lists have the same spacing
			SNew(SBox)
			.MinDesiredHeight(20.f)
			[
				SNew(SHorizontalBox)
				// The space of the expander arrow of the tree, so the favorites line up with the first level of the tree, as the
				// favorites of SContentBrowser
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SExpanderArrow, TableRow)
					.IndentAmount(10.f)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.f, 0.f, 2.f, 0.f)
				[
					SNew(SBox)
					.WidthOverride(16.f)
					.HeightOverride(16.f)
					[
						Icon
					]
				]
				// The rest of the row, so a long name ends with an ellipsis at the edge of the list
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.VAlign(VAlign_Center)
				[
					Label ? Label.ToSharedRef() : SNullWidget::NullWidget
				]
			]);
		// The same tooltip as the row of the table viewer
		TableViewerUtils::AssignRowToolTip(TableRow, Row);
		return TableRow;
	}

	void SContentSourceFavoritesList::OnFavoritesChanged()
	{
		if (const TSharedPtr<SNavigableContentView> PinnedView = View.Pin())
		{
			FavoriteRows = PinnedView->GetFavoriteRows();
			FavoritesList->RequestListRefresh();
			// A new favorite can be an item selected in the table viewer
			UpdateFavoritesSelection();
		}
	}

	void SContentSourceFavoritesList::OnFavoritesSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo)
	{
		using namespace UE::Editor::DataStorage;

		// The list sets its selection itself with Direct, in UpdateFavoritesSelection, and SListView::UpdateSelectionSet also sends
		// Direct when a refresh drops a selected favorite, which must not navigate. A selection made by an accessibility tool also
		// sends Direct, so that selection does not navigate either
		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (SelectInfo == ESelectInfo::Direct || !PinnedView)
		{
			return;
		}
		TArray<RowHandle> Folders;
		TArray<RowHandle> SelectedItems;
		for (const RowHandle Favorite : FavoritesList->GetSelectedItems())
		{
			if (PinnedView->IsNavigableRow(Favorite))
			{
				Folders.AddUnique(Favorite);
				continue;
			}
			if (PinnedView->IsListedInFolder(Favorite))
			{
				Folders.AddUnique(Storage->GetRelationObject(PinnedView->GetHierarchy()->NavigationHierarchy, Favorite));
				SelectedItems.AddUnique(Favorite);
			}
		}
		PinnedView->TurnOffFiltersHidingRows(SelectedItems);
		{
			TGuardValue<bool> FavoritesGuard(bIsSelectingFromFavorites, true);
			if (!Folders.IsEmpty())
			{
				PinnedView->NavigateToFolders(PinnedView->KeepCurrentFoldersFirst(Folders));
			}
			// The selected favorite items replace the selection of the table viewer, as a click on an item does, so a favorite
			// item which the list deselects is also deselected in the table viewer
			PinnedView->ClearSelection();
		}
		PinnedView->SelectRowsOnNextTick(MoveTemp(SelectedItems));
	}

	void SContentSourceFavoritesList::OnViewChanged()
	{
		// The list keeps the selection of a click in it until the table viewer selects the clicked items
		if (!bIsSelectingFromFavorites)
		{
			UpdateFavoritesSelection();
		}
	}

	void SContentSourceFavoritesList::UpdateFavoritesSelection()
	{
		using namespace UE::Editor::DataStorage;

		const TSharedPtr<SNavigableContentView> PinnedView = View.Pin();
		if (!PinnedView)
		{
			return;
		}
		TArray<RowHandle> Selection;
		for (const RowHandle Favorite : FavoriteRows)
		{
			const bool bIsNavigable = PinnedView->IsNavigableRow(Favorite);
			const bool bKeepsFolder = bIsNavigable && FavoritesList->IsItemSelected(Favorite) && PinnedView->GetCurrentFolders().Contains(Favorite);
			if (bKeepsFolder || (!bIsNavigable && PinnedView->IsSelected(Favorite)))
			{
				Selection.Add(Favorite);
			}
		}
		// The anchor of a Shift+click in the list stays while the selection stays. A new selection from the table viewer keeps the anchor
		// of the last click in the list, as SPathView keeps it when the Content Browser selects a folder
		const TArray<RowHandle> OldSelection = FavoritesList->GetSelectedItems();
		const bool bIsSameSelection = Selection.Num() == OldSelection.Num() && Algo::AllOf(Selection, [&OldSelection](RowHandle Favorite)
		{
			return OldSelection.Contains(Favorite);
		});
		if (bIsSameSelection)
		{
			return;
		}
		FavoritesList->ClearSelection();
		FavoritesList->SetItemSelection(Selection, /*bSelected=*/ true, ESelectInfo::Direct);
	}

	bool SContentSourceFavoritesList::IsParentOfCurrentFolder(UE::Editor::DataStorage::RowHandle Row) const
	{
		return ParentsOfCurrentFolders.Contains(Row);
	}

	void SContentSourceFavoritesList::UpdateParentsOfCurrentFolders()
	{
		ParentsOfCurrentFolders.Reset();
		if (const TSharedPtr<SNavigableContentView> PinnedView = View.Pin())
		{
			for (const UE::Editor::DataStorage::RowHandle Folder : PinnedView->GetCurrentFolders())
			{
				const TArray<UE::Editor::DataStorage::RowHandle> Path = PinnedView->BuildPathFromRoot(Folder);
				ParentsOfCurrentFolders.Append(MakeArrayView(Path).LeftChop(1));
			}
		}
	}
}
