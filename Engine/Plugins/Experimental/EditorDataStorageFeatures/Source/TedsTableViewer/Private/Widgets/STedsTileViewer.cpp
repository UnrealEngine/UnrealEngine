// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STedsTileViewer.h"
#include "TedsTableViewerColumn.h"
#include "Columns/SlateDelegateColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementDataStorageWidget.h"
#include "Widgets/STedsTableViewerRow.h"

namespace UE::Editor::DataStorage
{
	void STedsTileViewer::Construct(const FArguments& InArgs)
	{
		OnSelectionChanged = InArgs._OnSelectionChanged;
		WidgetPurpose = InArgs._WidgetPurpose;

		TArray<TWeakObjectPtr<const UScriptStruct>> Columns;
		TArray<FName> Purposes;
		
		Model = MakeShared<FTedsTableViewerModel>(InArgs._QueryStack, Columns, Purposes,
			FTedsTableViewerModel::FIsItemVisible::CreateSP(this, &STedsTileViewer::IsItemVisible));

		IEditorDataStorageUiProvider* StorageUi = Model->GetDataStorageUiProvider();
		
		if (ensure(StorageUi))
		{
			TedsWidget = StorageUi->CreateContainerTedsWidget(InvalidRowHandle);
			
			ChildSlot
			[
				TedsWidget->AsWidget()
			];
		}
		
		AddWidgetColumns();
		
		// Attribute binder to bind widget columns to attributes on the ListView
		FAttributeBinder Binder(TedsWidget->GetRowHandle());

		TileView = SNew(STileView<TableViewerItemPtr>)
			.ListItemsSource(&Model->GetItems())
			.OnGenerateTile(this, &STedsTileViewer::MakeTileWidget)
			.OnSelectionChanged(this, &STedsTileViewer::OnListSelectionChanged)
			.SelectionMode(InArgs._SelectionMode)
			.OnContextMenuOpening(Binder.BindEvent(&FWidgetContextMenuColumn::OnContextMenuOpening))
			.OnItemScrolledIntoView(Binder.BindEvent(&FWidgetRowScrolledIntoView::OnItemScrolledIntoView))
			.OnMouseButtonDoubleClick(Binder.BindEvent(&FWidgetDoubleClickedColumn::OnMouseButtonDoubleClick));

		TedsWidget->SetContent(TileView.ToSharedRef());
		
		// Whenever the model changes, refresh the list to update the UI
		Model->GetOnModelChanged().AddLambda([this]()
		{
			TileView->RequestListRefresh();
		});

		CreateTileWidgetConstructor();
	}

	void STedsTileViewer::CreateTileWidgetConstructor()
	{
		// We're going to use a custom column to represent our tile so we can use FTedsTableViewerModel with STileView which doesn't have the concept
		// of columns
		TSharedPtr<FTedsTableViewerColumn> Column;
		
		auto AssignWidgetToColumn = [&Column](TUniquePtr<FTypedElementWidgetConstructor> Constructor, TConstArrayView<TWeakObjectPtr<const UScriptStruct>>)
		{
			TSharedPtr<FTypedElementWidgetConstructor> WidgetConstructor(Constructor.Release());
			Column = MakeShared<FTedsTableViewerColumn>(TEXT("TileView"), WidgetConstructor);
			return false;
		};
	
		IEditorDataStorageUiProvider* StorageUi = GetMutableDataStorageFeature<IEditorDataStorageUiProvider>(UiFeatureName);

		StorageUi->CreateWidgetConstructors(WidgetPurpose, FMetaDataView(), AssignWidgetToColumn);

		if (Column)
		{
			Model->AddCustomColumn(Column.ToSharedRef());
		}
	}

	void STedsTileViewer::ForEachSelectedRow(TFunctionRef<void(RowHandle)> InCallback) const
	{
		TArray<TableViewerItemPtr> SelectedRows;
		TileView->GetSelectedItems(SelectedRows);

		for(TableViewerItemPtr& Row : SelectedRows)
		{
			InCallback(Row);
		}
	}

	RowHandle STedsTileViewer::GetWidgetRowHandle() const
	{
		return TedsWidget->GetRowHandle();
	}

	void STedsTileViewer::SetSelection(RowHandle Row, bool bSelected, const ESelectInfo::Type SelectInfo) const
	{
		FTedsRowHandle TedsRowHandle{ .RowHandle = Row };
		TileView->SetItemSelection(TedsRowHandle, bSelected, SelectInfo);

	}

	void STedsTileViewer::ScrollIntoView(RowHandle Row) const
	{
		FTedsRowHandle TedsRowHandle{ .RowHandle = Row };
		TileView->RequestScrollIntoView(TedsRowHandle);
	}

	void STedsTileViewer::ClearSelection() const
	{
		TileView->ClearSelection();
	}

	TSharedRef<SWidget> STedsTileViewer::AsWidget()
	{
		return AsShared();
	}

	TSharedRef<ITableRow> STedsTileViewer::MakeTileWidget(TableViewerItemPtr InItem,
	                                                      const TSharedRef<STableViewBase>& OwnerTable) const
	{
		TSharedPtr<SWidget> RowWidget = SNullWidget::NullWidget;
		
		if(TSharedPtr<FTedsTableViewerColumn> Column = Model->GetColumn("TileView"))
		{
			RowWidget = Column->ConstructRowWidget(InItem);
		}

		return SNew(STableRow<TableViewerItemPtr>, OwnerTable)
			[
				RowWidget.ToSharedRef()
			];
	}

	bool STedsTileViewer::IsItemVisible(TableViewerItemPtr InItem) const
	{
		return TileView->IsItemVisible(InItem);
	}

	void STedsTileViewer::OnListSelectionChanged(TableViewerItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		if(OnSelectionChanged.IsBound())
		{
			OnSelectionChanged.Execute(Item);
		}
	}

	void STedsTileViewer::AddWidgetColumns()
	{
		if(IEditorDataStorageProvider* DataStorage = Model->GetDataStorageInterface())
		{
			const RowHandle WidgetRowHandle = TedsWidget->GetRowHandle();
		
			if(DataStorage->IsRowAvailable(WidgetRowHandle))
			{
				// The table viewer should not show up as a row in a table viewer because that will cause all sorts of recursion issues
				DataStorage->AddColumn(WidgetRowHandle, FHideRowFromUITag::StaticStruct());

				// Columns we are going to bind to attributes on SListView
				DataStorage->AddColumn(WidgetRowHandle, FWidgetContextMenuColumn::StaticStruct());
				DataStorage->AddColumn(WidgetRowHandle, FWidgetRowScrolledIntoView::StaticStruct());
				DataStorage->AddColumn(WidgetRowHandle, FWidgetDoubleClickedColumn::StaticStruct());
			}
		}
	}
}


