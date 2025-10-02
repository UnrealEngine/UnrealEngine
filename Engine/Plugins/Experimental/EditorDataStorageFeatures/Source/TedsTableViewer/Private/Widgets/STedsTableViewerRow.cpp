// Copyright Epic Games, Inc. All Rights Reserved.


#include "Widgets/STedsTableViewerRow.h"

#include "Editor.h"
#include "TedsDragDropOp.h"
#include "TedsDropOperations.h"
#include "TedsTableViewerColumn.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "Widgets/STedsTableViewer.h"

namespace UE::Editor::DataStorage
{
	void STedsTableViewerRow::Construct(const FArguments& InArgs, TSharedRef<STableViewBase> OwnerTableView, TSharedRef<FTedsTableViewerModel> InTableViewerModel, TWeakPtr<const ITableViewer> InTableViewer)
	{
		Item = InArgs._Item;
		TableViewerModel = MoveTemp(InTableViewerModel);
		WeakTableViewer = MoveTemp(InTableViewer);
		ParentWidgetRowHandle = InArgs._ParentWidgetRowHandle;
		ItemHeight = InArgs._ItemHeight;

		const auto Args = FSuperRowType::FArguments()
		.Padding(InArgs._Padding)
		.OnDragDetected(this, &STedsTableViewerRow::HandleOnDragDetected)
		.OnDragEnter(this, &STedsTableViewerRow::HandleOnDragEnter)
		.OnAcceptDrop(this, &STedsTableViewerRow::HandleOnAcceptDrop)
		.OnDragLeave(this, &STedsTableViewerRow::HandleOnDragLeave)
		.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("SceneOutliner.TableViewRow"));

		SMultiColumnTableRow<TableViewerItemPtr>::Construct(Args, MoveTemp(OwnerTableView));
	}

	TSharedRef<SWidget> STedsTableViewerRow::GenerateWidgetForColumn(const FName& ColumnName)
	{
		if(TSharedPtr<FTedsTableViewerColumn> Column = TableViewerModel->GetColumn(ColumnName))
		{
			auto WidgetRowSetupDelegate = [this] (ICoreProvider& InStorage, const RowHandle& InUIRowHandle)
			{
				InStorage.AddColumn(InUIRowHandle, FTableRowParentColumn{ .Parent = ParentWidgetRowHandle });
			};

			if (TSharedPtr<SWidget> RowWidget = Column->ConstructRowWidget(Item, WidgetRowSetupDelegate))
			{
				return SNew(SBox)
						.HeightOverride(this, &STedsTableViewerRow::GetCurrentItemHeight)
						.MinDesiredHeight(20.f)
						.VAlign(VAlign_Center)
						[
							RowWidget.ToSharedRef()
						];
			}
		}

		return SNullWidget::NullWidget;
	}

	FOptionalSize STedsTableViewerRow::GetCurrentItemHeight() const
	{
		return ItemHeight.IsSet() ? ItemHeight.Get() : FOptionalSize();
	}

	void STedsTableViewerRow::HandleOnDragEnter(const FDragDropEvent& DragDropEvent)
	{
		if (ICoreProvider* Storage = TableViewerModel->GetDataStorageInterface())
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
				if (TSharedPtr<Widgets::FTedsDragDropOp> Operation = DragDropEvent.GetOperationAs<Widgets::FTedsDragDropOp>())
				{
					RowHandle TargetRow = Item;
		
					for (RowHandle SourceRow : Operation->GetRows())
					{
						FScopedRow InputRow = DropFactory->CreateInputRow(TargetRow, SourceRow, true);

						bool bResult = DropFactory->Test(InputRow.GetRow());

						// Currently the description of the last operation will take precedence, we might want support for batched tests in the future
						if (const FText* Description = DragAndDrop::Helpers::GetDescription(*Storage, InputRow.GetRow()))
						{
							Operation->CurrentHoverText = *Description;
						}

						// No need to test further if any operation failed
						if (!bResult)
						{
							return;
						}

						Operation->SetDropStatus(Widgets::SomeRowsPass);
					}

					Operation->SetDropStatus(Widgets::AllRowsPass);
				}
			}
		}

	}

	void STedsTableViewerRow::HandleOnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		if (ICoreProvider* Storage = TableViewerModel->GetDataStorageInterface())
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
				if (TSharedPtr<Widgets::FTedsDragDropOp> Operation = DragDropEvent.GetOperationAs<Widgets::FTedsDragDropOp>())
				{
					// Reset the drop test result since we are leaving this row
					Operation->SetDropStatus(Widgets::NoTestsRun);
				}
			}
		}
	}

	FReply STedsTableViewerRow::HandleOnAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TableViewerItemPtr InItem)
	{
		if (ICoreProvider* Storage = TableViewerModel->GetDataStorageInterface())
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
				if (TSharedPtr<Widgets::FTedsDragDropOp> Operation = DragDropEvent.GetOperationAs<Widgets::FTedsDragDropOp>())
				{
					// We currently only allow drop if all rows pass the test
					if (Operation->GetDropStatus() == Widgets::AllRowsPass)
					{
						RowHandle TargetRow = Item;
						FText OutDescription;
		
						for (RowHandle SourceRow : Operation->GetRows())
						{
							FScopedRow InputRow = DropFactory->CreateInputRow(TargetRow, SourceRow, false);
							DropFactory->Apply(InputRow.GetRow());
						}

						return FReply::Handled();
					}
				}
			}
		}

		return FReply::Unhandled();
	}

	FReply STedsTableViewerRow::HandleOnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
	{
		// TEDS UI TODO: some way to check whether this table viewer allows drag/drop? Column on widget row?
		if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
		{
			if (TSharedPtr<const ITableViewer> TableViewer = WeakTableViewer.Pin())
			{
				FRowHandleArray Rows;
				TableViewer->ForEachSelectedRow([&Rows](RowHandle Row)
				{
					Rows.Add(Row);
				});
				
				TSharedRef<Widgets::FTedsDragDropOp> Operation = Widgets::FTedsDragDropOp::New(MoveTemp(Rows));
				return FReply::Handled().BeginDragDrop(Operation);
			}
		}

		return FReply::Unhandled();
	}

	TSharedRef<SWidget> SHierarchyViewerRow::GenerateWidgetForColumn(const FName& ColumnName)
	{
		TSharedRef<SWidget> ActualWidget = STedsTableViewerRow::GenerateWidgetForColumn(ColumnName);

		// We show the expander arrow on the first column only
		if (TableViewerModel->GetColumnIndex(ColumnName) == 0)
		{
			return SNew(SBox)
				.MinDesiredHeight(20.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(6.f, 0.f, 0.f, 0.f)
					[
						SNew(SExpanderArrow, SharedThis(this)).IndentAmount(12)
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						ActualWidget
					]
				];
		}

		return ActualWidget;
	}
} // namespace UE::Editor::DataStorage
