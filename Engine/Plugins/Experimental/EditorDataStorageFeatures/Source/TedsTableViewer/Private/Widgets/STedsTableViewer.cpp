// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STedsTableViewer.h"

#include "Columns/SlateDelegateColumns.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/Widgets/WidgetDropHandler.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementDataStorageWidget.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/STedsTableViewerRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "STedsTableViewer"

namespace UE::Editor::DataStorage
{
	STedsTableViewer::STedsTableViewer()
	{
	}

	STedsTableViewer::~STedsTableViewer()
	{
		if(TedsWidget.IsValid() && Model.IsValid())
		{
			if (bPersistUIRowsOnClose)
			{
				TableViewerUtils::DeactivateAllTableViewerUIRows(Model->GetDataStorageInterface(), TedsWidget->GetRowHandle(), &ConditionalUIRowTags);
			}
			else
			{
				TableViewerUtils::RemoveAllTableViewerUIRows(Model->GetDataStorageInterface(), TedsWidget->GetRowHandle());
			}
		}
	}
	
	void STedsTableViewer::Construct(const FArguments& InArgs)
	{
		OnSelectionChanged = InArgs._OnSelectionChanged;
		GetCustomTableViewerRowMapping = InArgs._GetCustomTableViewerRowMapping;
		bPersistUIRowsOnClose = InArgs._PersistUIRowsOnClose;
		EmptyRowsMessage = InArgs._EmptyRowsMessage;
		ItemHeight = InArgs._ItemHeight;
		ItemPadding = InArgs._ItemPadding;
		bGenerateRowToolTip = InArgs._GenerateRowToolTip;
		bIsReadOnly = InArgs._IsReadOnly;
		bAllowHorizontalScrolling = InArgs._AllowHorizontalScrolling;
		MinColumnWidth = InArgs._MinColumnWidth;
		ConditionalUIRowTags = InArgs._ConditionalUIRowTags;
		OnSetupCellWidgetRow = InArgs._OnSetupCellWidgetRow;

		IUiProvider::FPurposeID CellWidgetPurpose = InArgs._CellWidgetPurpose;

		IUiProvider* StorageUi = GetMutableDataStorageFeature<IUiProvider>(UiFeatureName);

		if (!ensureMsgf(StorageUi, TEXT("Cannot use STedsTableViewer without TEDS UI being initialized")))
		{
			return;
		}

		if (!CellWidgetPurpose.IsSet())
		{
			CellWidgetPurpose = StorageUi->GetGeneralWidgetPurposeID();
		}

		IUiProvider::FPurposeID HeaderWidgetPurpose = InArgs._HeaderWidgetPurpose;

		if (!HeaderWidgetPurpose.IsSet())
		{
			HeaderWidgetPurpose = IUiProvider::FPurposeInfo("General", "Header", NAME_None).GeneratePurposeID();
		}
		
		Model = MakeShared<FTedsTableViewerModel>(FTedsTableViewerModel::FArguments{
			.RowQueryStack = InArgs._QueryStack,
			.RequestedColumns = InArgs._Columns,
			.GenericMetaData = InArgs._GenericMetaData,
			.ColumnMetaData = InArgs._ColumnMetaData,
			.CellWidgetPurpose = CellWidgetPurpose,
			.HeaderWidgetPurpose = HeaderWidgetPurpose,
			.IsItemVisibleDelegate = FTedsTableViewerModel::FIsItemVisible::CreateSP(this, &STedsTableViewer::IsItemVisible),
			.PrimaryColumn = InArgs._PrimaryColumn,
			.bShowHiddenRows = InArgs._ShowHiddenRows,
			.bReadOnly = InArgs._IsReadOnly
		});

		InstanceCounter++;
		GeneratedTableViewerIdentifier = FName("TEDSTableViewerID", InstanceCounter);
		SetTableViewerIdentifier(InArgs._TableViewerIdentifier);
		
		HiddenColumnNames = InArgs._HiddenColumnNames;
		OnHiddenColumnsChanged = InArgs._OnHiddenColumnsChanged;
		HeaderRowWidget = SNew( SHeaderRow )
							.CanSelectGeneratedColumn(InArgs._CanSelectGeneratedColumn)
							.Visibility(InArgs._HeaderRowVisibility)
							.OnHiddenColumnsListChanged(this, &STedsTableViewer::OnHeaderRowHiddenColumnsChanged);

		TedsWidget = StorageUi->CreateContainerTedsWidget(InvalidRowHandle);
			
		ChildSlot
		[
			TedsWidget->AsWidget()
		];
		
		AddWidgetColumns();

		// Attribute binder to bind widget columns to attributes on the ListView
		FAttributeBinder Binder(TedsWidget->GetRowHandle());

		if (bAllowHorizontalScrolling)
		{
			VerticalScrollBar = SNew(SScrollBar)
				.Orientation(Orient_Vertical)
				.Style(&FAppStyle::Get().GetWidgetStyle<FScrollBarStyle>("ScrollBar"));

			HorizontalScrollBar = SNew(SScrollBar)
				.Orientation(Orient_Horizontal)
				.Style(&FAppStyle::Get().GetWidgetStyle<FScrollBarStyle>("ScrollBar"));
		}

		// Only checked when some rows can be unselectable, so other viewers don't pay for the lookup
		STedsListView::FIsSelectableOrNavigable IsSelectableOrNavigable;
		if (ConditionalUIRowTags.HasTag(FTedsTableViewerUnselectableRowTag::StaticStruct()))
		{
			IsSelectableOrNavigable = STedsListView::FIsSelectableOrNavigable::CreateSP(this, &STedsTableViewer::IsItemSelectableOrNavigable);
		}

		ListView = SNew(STedsListView)
			.HeaderRow(HeaderRowWidget)
			.ListItemsSource(&Model->GetItems())
			.OnGenerateRow(this, &STedsTableViewer::MakeTableRowWidget)
			.OnSelectionChanged(this, &STedsTableViewer::OnListSelectionChanged)
			.OnIsSelectableOrNavigable(IsSelectableOrNavigable)
			.OnKeyDownHandler(this, &STedsTableViewer::OnKeyDownHandler)
			.SelectionMode(InArgs._ListSelectionMode)
			.AllowDragToScroll(InArgs._AllowDragToScroll)
			.ExternalScrollbar(VerticalScrollBar)
			.ConsumeMouseWheel(bAllowHorizontalScrolling ? EConsumeMouseWheel::Always : EConsumeMouseWheel::WhenScrollingPossible)
			.AllowOverscroll(bAllowHorizontalScrolling ? EAllowOverscroll::No : EAllowOverscroll::Yes)
			.OnContextMenuOpening(Binder.BindEvent(&FWidgetContextMenuColumn::OnContextMenuOpening))
			.OnItemScrolledIntoView(Binder.BindEvent(&FWidgetRowScrolledIntoView::OnItemScrolledIntoView))
			.OnMouseButtonDoubleClick(Binder.BindEvent(&FWidgetDoubleClickedColumn::OnMouseButtonDoubleClick));

		if (bAllowHorizontalScrolling)
		{
			CreateScrollableContent();
		}

		CreateInternalWidget();
		
		// Add each Teds column from the model to our header row widget
		AddHeaderRowColumns();

		// Whenever the model changes, refresh the list to update the UI
		Model->GetOnModelChanged().AddRaw(this, &STedsTableViewer::OnModelChanged);
	}

	void STedsTableViewer::OnModelChanged()
	{
		// Check if the model hasn't been initialized yet, if so, run any Post initialization/deferred actions
		if (!bModelInitialized)
		{
			if (const TSharedPtr<QueryStack::IRowNode> RowNode = Model->GetRowNode())
			{
				if (RowNode->GetRevision() != QueryStack::INode::UninitializedRevisionId)
				{
					InitializeAllTableViewerUIRows();
					bModelInitialized = true;

					// Items selected before the first model update may turn out to be unselectable
					ListView->DeselectUnselectableItems();
				}
			}
		}
		else
		{
			// Rows (or what the conditions depend on) may have changed. Covers every item rather than only the generated rows, since the list
			// asks about items that have no row widget yet, e.g. when navigating with the keyboard.
			RefreshConditionalUIRowTags();
		}
		
		ListView->RequestListRefresh();
		if (PendingRowToScrollTo != InvalidRowHandle)
		{
			if (IsSelected(PendingRowToScrollTo))
			{
				ScrollIntoView(PendingRowToScrollTo);
			}
			PendingRowToScrollTo = InvalidRowHandle;
		}
		CreateInternalWidget();
	}

	void STedsTableViewer::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		if (!IsReadOnly() && DropHandler)
		{
			DropHandler->OnDragEnter(MyGeometry, DragDropEvent);
		}
	}

	FReply STedsTableViewer::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		return (!IsReadOnly() && DropHandler) ? DropHandler->OnDragOver(MyGeometry, DragDropEvent) : FReply::Unhandled();
	}

	void STedsTableViewer::OnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		if (!IsReadOnly() && DropHandler)
		{
			DropHandler->OnDragLeave(DragDropEvent);
		}
		
		if (ICoreProvider* DataStorage = Model->GetDataStorageInterface())
		{
			DataStorage->RemoveColumn<FTableViewerDropInfoColumn>(GetWidgetRowHandle());
		}
	}

	FReply STedsTableViewer::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
	{
		FReply Reply = (!IsReadOnly() && DropHandler) ? DropHandler->OnDrop(MyGeometry, DragDropEvent) : FReply::Unhandled();
		if (ICoreProvider* DataStorage = Model->GetDataStorageInterface())
		{
			DataStorage->RemoveColumn<FTableViewerDropInfoColumn>(GetWidgetRowHandle());
		}
		return Reply;
	}

	void STedsTableViewer::SetDropHandler(TUniquePtr<FWidgetDropHandler> InDropHandler)
	{
		DropHandler = MoveTemp(InDropHandler);
	}

	void STedsTableViewer::SetReadOnly(bool bInIsReadOnly)
	{
		bIsReadOnly = bInIsReadOnly;
		Model->SetReadOnly(bInIsReadOnly);
		RefreshColumnWidgets();
		ListView->RebuildList();
	}

	void STedsTableViewer::RequestListRefresh()
	{
		ListView->RequestListRefresh();
	}

	void STedsTableViewer::AddWidgetColumns()
	{
		if(ICoreProvider* DataStorage = Model->GetDataStorageInterface())
		{
			const RowHandle WidgetRowHandle = TedsWidget->GetRowHandle();
		
			if(DataStorage->IsRowAvailable(WidgetRowHandle))
			{
				// The table viewer should not show up as a row in a table viewer because that will cause all sorts of recursion issues
				DataStorage->AddColumn(WidgetRowHandle, FHideRowFromUITag::StaticStruct());

				// Columns we are going to bind to attributes on SListView
				DataStorage->AddColumns<FTableViewerTag, FWidgetContextMenuColumn, FWidgetRowScrolledIntoView,
					FWidgetDoubleClickedColumn, FTableViewerSelectionChangedColumn, FTableViewerRenameSelectionColumn>(WidgetRowHandle);
				DataStorage->AddColumn(WidgetRowHandle, FTableViewerReferenceColumn{.TableViewerWeak = SharedThis(this)});
				DataStorage->AddColumn(WidgetRowHandle, FTedsTableViewerIdentifierColumn{ .Identifier = TableViewerIdentifier });
			}
		}
	}

	void STedsTableViewer::CreateInternalWidget()
	{
		TSharedPtr<SWidget> ContentWidget;

		// If there are no rows and the table viewer wants to show a message
		if(Model->GetRowCount() == 0 && EmptyRowsMessage.IsSet())
		{
			ContentWidget = 
				SNew(SBox)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.Text(EmptyRowsMessage)
					];
		}
		else if(Model->GetColumnCount() == 0)
		{
			ContentWidget =
				SNew(SBox)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.Text(LOCTEXT("EmptyTableViewerColumnsText", "No columns found to display."))
					];
		}
		else
		{
			ContentWidget = ScrollableContent.IsValid() ? ScrollableContent : ListView;
		}

		TedsWidget->SetContent(ContentWidget.ToSharedRef());
	}

	void STedsTableViewer::CreateScrollableContent()
	{
		ScrollableContent =
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.FillHeight(1.f)
			[
				SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SAssignNew(HorizontalScrollBox, SScrollBox)
					.Orientation(Orient_Horizontal)
					.ExternalScrollbar(HorizontalScrollBar)
					+SScrollBox::Slot()
					[
						SNew(SBox)
						.WidthOverride(this, &STedsTableViewer::GetScrollableContentWidth)
						[
							ListView.ToSharedRef()
						]
					]
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					VerticalScrollBar.ToSharedRef()
				]
			]
			+SVerticalBox::Slot()
			.AutoHeight()
			[
				HorizontalScrollBar.ToSharedRef()
			];
	}

	FOptionalSize STedsTableViewer::GetScrollableContentWidth() const
	{
		const float ColumnsWidth = static_cast<float>(Model->GetColumnCount()) * MinColumnWidth;
		const float ViewportWidth = HorizontalScrollBox.IsValid()
			? HorizontalScrollBox->GetTickSpaceGeometry().GetLocalSize().X
			: 0.f;

		return FMath::Max(ColumnsWidth, ViewportWidth);
	}

	void STedsTableViewer::RefreshColumnWidgets()
	{
		HeaderRowWidget->ClearColumns();
		AddHeaderRowColumns();

		CreateInternalWidget();
	}

	void STedsTableViewer::AddHeaderRowColumns()
	{
		TGuardValue<bool> AddingColumnsGuard(bIsAddingHeaderRowColumns, true);
		bool bHasShownColumn = false;
		FName FirstHiddenColumnName;
		Model->ForEachColumn([this, &bHasShownColumn, &FirstHiddenColumnName](const TSharedRef<FTedsTableViewerColumn>& Column)
		{
			// The header row owns the column, which is added hidden when it is saved as hidden, so the rows build their widgets once
			SHeaderRow::FColumn* HeaderColumn = new SHeaderRow::FColumn(Column->ConstructHeaderRowColumn());
			if (!HeaderColumn->ShouldGenerateWidget.IsSet() && HiddenColumnNames.Contains(Column->GetSavedName()))
			{
				HeaderColumn->bIsVisible = false;
				if (FirstHiddenColumnName.IsNone())
				{
					FirstHiddenColumnName = HeaderColumn->ColumnId;
				}
			}
			else
			{
				bHasShownColumn = true;
			}
			HeaderRowWidget->AddColumn(*HeaderColumn);
		});
		// A view with no shown column has no header to show a column again, such as after the columns of the model changed
		if (!bHasShownColumn && !FirstHiddenColumnName.IsNone())
		{
			HeaderRowWidget->SetShowGeneratedColumn(FirstHiddenColumnName, true);
		}
	}

	void STedsTableViewer::OnHeaderRowHiddenColumnsChanged()
	{
		// The viewer keeps the hidden columns through a refresh of the columns only for an owner which saves them
		if (bIsAddingHeaderRowColumns || !OnHiddenColumnsChanged.IsBound())
		{
			return;
		}
		TArray<FName> NewHiddenColumnNames = HiddenColumnNames;
		bool bHasShownColumn = false;
		Model->ForEachColumn([this, &NewHiddenColumnNames, &bHasShownColumn](const TSharedRef<FTedsTableViewerColumn>& Column)
		{
			if (HeaderRowWidget->IsColumnVisible(Column->GetColumnName()))
			{
				NewHiddenColumnNames.Remove(Column->GetSavedName());
				bHasShownColumn = true;
			}
			else
			{
				NewHiddenColumnNames.AddUnique(Column->GetSavedName());
			}
		});
		// The header row hides every column for its "None" entry, and a view with no shown column has no header to show them again,
		// so the saved names stay as at the last change, and the next refresh of the columns shows them
		if (!bHasShownColumn)
		{
			return;
		}
		HiddenColumnNames = MoveTemp(NewHiddenColumnNames);
		OnHiddenColumnsChanged.ExecuteIfBound();
	}

	
	void STedsTableViewer::OnListSelectionChanged(TableViewerItemPtr Item, ESelectInfo::Type SelectInfo)
	{
		if(OnSelectionChanged.IsBound())
		{
			OnSelectionChanged.Execute(Item, SelectInfo);
		}

		// Some systems can only access the table viewer by the row handle so also fire the selection changed event on the column
		if (ICoreProvider* Storage = Model->GetDataStorageInterface())
		{
			if (FTableViewerSelectionChangedColumn* Column = Storage->GetColumn<FTableViewerSelectionChangedColumn>(GetWidgetRowHandle()))
			{
				if (Column->OnSelectionChanged)
				{
					Column->OnSelectionChanged->Broadcast();
				}
			}
		}
	}

	void STedsTableViewer::SetTableViewerIdentifier(const FName& NewIdentifier)
	{
		// Only use this function when it is necessary to get a name after initialization, the rows associated with the
		// previous name will be removed regardless of the bRemoveTableViewerRowsOnClose argument and re-initialized.
		// If the model hasn't been initialized yet, there are no rows to remove so we can skip this
		if (bModelInitialized && TedsWidget.IsValid() && Model.IsValid())
		{
			// Remove while set to the old identifier rather than deactivating rows
			TableViewerUtils::RemoveAllTableViewerUIRows(Model->GetDataStorageInterface(), GetWidgetRowHandle());
		}
 
		TableViewerIdentifier = NewIdentifier.IsNone() ? GeneratedTableViewerIdentifier : NewIdentifier;
		
		// During Construct the widget row doesn't exist yet, and AddWidgetColumns adds the column instead
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage && TedsWidget.IsValid())
		{
			if (FTedsTableViewerIdentifierColumn* IdentifierColumn = Storage->GetColumn<FTedsTableViewerIdentifierColumn>(GetWidgetRowHandle()))
			{
				IdentifierColumn->Identifier = TableViewerIdentifier;
			}
		}

		// If the model hasn't been initialized yet, we can skip initializing the new rows as it will be done later
		if (bModelInitialized)
		{
			// We want to reinitialize the current rows as table viewer row UI rows under the new mapping
			InitializeAllTableViewerUIRows();

			// Cells already built carry the old identifier's tag, so rebuild them
			ListView->RebuildList();
		}
	}

	const UScriptStruct* STedsTableViewer::GetCellWidgetTag() const
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return Storage ? TableViewerUtils::GetTableViewerCellWidgetTag(*Storage, TableViewerIdentifier) : nullptr;
	}

	void STedsTableViewer::SetQueryStack(TSharedPtr<QueryStack::IRowNode> InRowQueryStack)
	{
		Model->SetQueryStack(InRowQueryStack);
	}

	void STedsTableViewer::SetColumns(const TArray<TWeakObjectPtr<const UScriptStruct>>& InColumns)
	{
		Model->SetColumns(InColumns);
		RefreshColumnWidgets();
	}

	void STedsTableViewer::AddCustomRowWidget(const TSharedRef<FTedsTableViewerColumn>& InColumn)
	{
		AddCustomRowWidget(InColumn, true);
	}
	
	void STedsTableViewer::AddCustomRowWidget(const TSharedRef<FTedsTableViewerColumn>& InColumn, const bool bPlaceAtFront)
	{
		Model->AddCustomRowWidget(InColumn, bPlaceAtFront);
		RefreshColumnWidgets();
	}

	void STedsTableViewer::ForEachSelectedRow(TFunctionRef<void(RowHandle)> InCallback) const
	{
		TArray<TableViewerItemPtr> SelectedRows;
		ListView->GetSelectedItems(SelectedRows);

		for(TableViewerItemPtr& Row : SelectedRows)
		{
			InCallback(Row);
		}
	}

	RowHandle STedsTableViewer::GetWidgetRowHandle() const
	{
		return TedsWidget->GetRowHandle();
	}

	void STedsTableViewer::SetSelection(RowHandle Row, bool bSelected, const ESelectInfo::Type SelectInfo) const
	{
		// The list would refuse the item but still signal a selection change
		if (bSelected && !IsItemSelectableOrNavigable(Row))
		{
			return;
		}

		FTedsRowHandle TedsRowHandle = Row;
		ListView->SetItemSelection(TedsRowHandle, bSelected, SelectInfo);
	}

	void STedsTableViewer::ScrollIntoView(RowHandle Row) const
	{
		FTedsRowHandle TedsRowHandle = Row;
		ListView->RequestScrollIntoView(TedsRowHandle);
	}

	void STedsTableViewer::ScrollIntoViewAfterRefresh(RowHandle Row)
	{
		PendingRowToScrollTo = Row;
	}
	
	void STedsTableViewer::ClearSelection() const
	{
		ListView->ClearSelection();
	}

	TSharedRef<SWidget> STedsTableViewer::AsWidget()
	{
		return AsShared();
	}

	bool STedsTableViewer::IsSelected(RowHandle InRow) const
	{
		FTedsRowHandle TedsRowHandle = InRow;
		return ListView->IsItemSelected(TedsRowHandle);
	}

	bool STedsTableViewer::IsSelectedExclusively(RowHandle InRow) const
	{
		return IsSelected(InRow) && ListView->GetNumItemsSelected() == 1;
	}

	bool STedsTableViewer::IsItemVisible(TableViewerItemPtr InItem) const
	{
		return ListView->IsItemVisible(InItem);
	}
	
	void STedsTableViewer::GetTableViewerRowMapping(const FName& InTableViewerIdentifier, const RowHandle InRow, FMapKey& OutMapKey) const
	{
		if(GetCustomTableViewerRowMapping.IsBound())
		{
			GetCustomTableViewerRowMapping.Execute(InTableViewerIdentifier, InRow, OutMapKey);
			if (OutMapKey.IsSet())
			{
				return;
			}
		}
		TableViewerUtils::CreateRowMappingKey(InTableViewerIdentifier, InRow, OutMapKey);
	}

	RowHandle STedsTableViewer::AddOrFindTableViewerUIRow(const TableViewerItemPtr InItem) const
	{
		if (ICoreProvider* Storage = Model->GetDataStorageInterface())
		{
			FMapKey MappingKey;
			GetTableViewerRowMapping(TableViewerIdentifier, InItem, MappingKey);
			// If the row already existed but was removed from TreeView's SparseItemInfos (Searching, Filters, etc.), re-expand it
			if (const RowHandle ExistingRow = Storage->LookupMappedRow(TableViewerUIRowMappingDomain, MappingKey); Storage->IsRowAvailable(ExistingRow))
			{
				Storage->RemoveColumns<FTedsTableViewerInactiveRowTag>(ExistingRow);
				TableViewerUtils::UpdateTableViewerUIRowReference(*Storage, ExistingRow, InItem);
				// A persisted UI row is still parented to the viewer that created it. Move it under this one so this viewer's cleanup finds it.
				const FHierarchyHandle WidgetHierarchyHandle = Storage->FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName());
				if (Storage->GetParentRow(WidgetHierarchyHandle, ExistingRow) != GetWidgetRowHandle())
				{
					Storage->SetParentRow(WidgetHierarchyHandle, ExistingRow, GetWidgetRowHandle());
				}
				return ExistingRow;
			}
			else
			{
				const RowHandle AddedRow = Storage->AddRow(Storage->FindTable(TableViewerUtils::GetRowWidgetTableName()));
				Storage->AddColumn(AddedRow, FTypedElementRowReferenceColumn{ .Row = InItem });
				
				Storage->SetParentRow(Storage->FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName()), AddedRow, GetWidgetRowHandle());
				Storage->MapRow(TableViewerUIRowMappingDomain, MappingKey, AddedRow);
				// Reused UI rows are kept up to date by model changes and RefreshConditionalUIRowTags, which also deselect
				ConditionalUIRowTags.Apply(*Storage, MakeArrayView(&AddedRow, 1));
				
				return AddedRow;
			}
		}

		return InvalidRowHandle;
	}

	void STedsTableViewer::RefreshConditionalUIRowTags()
	{
		// Before the model is initialized there are no UI rows yet, and initializing it applies the tags
		if (bModelInitialized && !ConditionalUIRowTags.IsEmpty())
		{
			// Creates or reactivates a UI row for every item, then applies the tags
			InitializeAllTableViewerUIRows();

			// Rows that just became unselectable can't stay selected
			ListView->DeselectUnselectableItems();
		}
	}

	bool STedsTableViewer::IsItemSelectableOrNavigable(TableViewerItemPtr InItem) const
	{
		const ICoreProvider* Storage = Model->GetDataStorageInterface();
		return !Storage || TableViewerUtils::IsTableViewerUIRowSelectable(*Storage,
			TableViewerUtils::FindTableViewerUIRow(*Storage, TableViewerIdentifier, InItem, GetCustomTableViewerRowMapping));
	}

	void STedsTableViewer::InitializeAllTableViewerUIRows() const
	{
		TableViewerUtils::InitializeAllTableViewerUIRows(
			Model->GetDataStorageInterface(),
			Model->GetItems(), 
			TableViewerUtils::FGetTableViewerRowMapping::CreateSP(this, &STedsTableViewer::GetTableViewerRowMapping), 
			TableViewerIdentifier, 
			GetWidgetRowHandle(),
			/*bAddHierarchyTags=*/false,
			&ConditionalUIRowTags);
	}

	FReply STedsTableViewer::OnKeyDownHandler(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		return FReply::Unhandled();
	}

	TSharedRef<ITableRow> STedsTableViewer::MakeTableRowWidget(TableViewerItemPtr InItem, const TSharedRef<STableViewBase>& OwnerTable)
	{
		const RowHandle TableViewerRowUIRow = AddOrFindTableViewerUIRow(InItem);
		
		return SNew(STedsTableViewerRow, OwnerTable, Model.ToSharedRef(), SharedThis(this))
				.ItemHeight(ItemHeight)
				.Padding(ItemPadding)
				.WidgetRowHandle(TableViewerRowUIRow)
				.TableViewerWidgetRowHandle(GetWidgetRowHandle())
				.Item(InItem)
				.GenerateToolTip(bGenerateRowToolTip)
				.IsReadOnly(IsReadOnly())
				.OnSetupCellWidgetRow(OnSetupCellWidgetRow);
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE //"STedsTableViewer"

