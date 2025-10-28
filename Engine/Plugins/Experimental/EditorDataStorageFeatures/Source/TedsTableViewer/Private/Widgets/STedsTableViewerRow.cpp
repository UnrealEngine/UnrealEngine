// Copyright Epic Games, Inc. All Rights Reserved.


#include "Widgets/STedsTableViewerRow.h"

#include "Columns/SlateDelegateColumns.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Editor.h"
#include "Elements/Columns/TypedElementHiearchyColumns.h"
#include "TedsDragDropOp.h"
#include "TedsDropOperations.h"
#include "TedsDropOperationsUtility.h"
#include "TedsTableViewerColumn.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/STedsTableViewer.h"

#define LOCTEXT_NAMESPACE "TedsTableViewerRow"

namespace UE::Editor::DataStorage
{
	namespace TedsTableViewerRow_Private
	{
		struct FDropResult
		{
			bool  bCanDrop = false;
			FText Hint     = FText();
		};

		static void UpdateOperationDecorator(FDragDropOperation& Operation, TOptional<FDropResult> Result)
		{
			Operation.SetDecoratorVisibility(true);
			if (Operation.IsOfType<FDecoratedDragDropOp>())
			{
				static constexpr TCHAR BrushName_Ok[] = TEXT("Graph.ConnectorFeedback.OK");
				static constexpr TCHAR BrushName_Error[] = TEXT("Graph.ConnectorFeedback.Error");

				FDecoratedDragDropOp& DecoratedOp = static_cast<FDecoratedDragDropOp&>(Operation);
				if (Result)
				{
					DecoratedOp.SetToolTip(Result->Hint, FAppStyle::GetBrush(Result->bCanDrop ? BrushName_Ok : BrushName_Error));
				}
				else
				{
					DecoratedOp.ResetToDefaultToolTip();
				}

			}
			else if (Result)
			{
				Operation.SetCursorOverride(Result->bCanDrop ? EMouseCursor::Default : EMouseCursor::SlashedCircle);
			}
			else
			{
				Operation.SetCursorOverride({});
			}
		}
	}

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
			// Lambda so we can access member function (capturing this is safe since this lambda is run immediately and discarded)
			auto WidgetRowSetupDelegate = [this] (ICoreProvider& InStorage, const RowHandle& InUIRowHandle)
			{
				SetupWidgetColumns(InStorage, InUIRowHandle);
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

	void STedsTableViewerRow::SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle)
	{
		const FHierarchyHandle WidgetHierarchy = InStorage.FindHierarchyByName(TableViewerUtils::GetWidgetHierarchyName());
		InStorage.SetParentRow(WidgetHierarchy, InUIRowHandle, ParentWidgetRowHandle);

		// Currently only this column is needed (not FExternalWidgetExclusiveSelectionColumn) since the double-click action will automatically
		// deselect all and select only the desired row. 
		InStorage.AddColumn(InUIRowHandle, FExternalWidgetSelectionColumn { .IsSelected = FIsSelected::CreateSP(this, &STedsTableViewerRow::IsSelected)});
	}

	FOptionalSize STedsTableViewerRow::GetCurrentItemHeight() const
	{
		return ItemHeight.IsSet() ? ItemHeight.Get() : FOptionalSize();
	}

	void STedsTableViewerRow::HandleOnDragEnter(const FDragDropEvent& DragDropEvent)
	{
		ensureMsgf(ValidDropOperation == nullptr, TEXT("Expected last drop operation to be cleared."));

		if (TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation())
		{
			TedsTableViewerRow_Private::FDropResult Result;
		if (ICoreProvider* Storage = TableViewerModel->GetDataStorageInterface())
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
					RowHandle TargetRow = Item;

					FRowHandleArray DraggedRows;
					UE::Editor::DataStorage::DragAndDrop::GetRowsFromData(DraggedRows, *Operation);
					for (RowHandle SourceRow : DraggedRows.GetRows())
					{
						FScopedRow InputRow = DropFactory->CreateInputRowScoped(TargetRow, SourceRow, true);

						Result.bCanDrop = DropFactory->Test(InputRow.GetRow()) != InvalidRowHandle;

						// Currently the description of the last operation will take precedence, we might want support for batched tests in the future
						if (const FText* Description = DragAndDrop::Helpers::GetDescription(*Storage, InputRow.GetRow()))
						{
							Result.Hint = *Description;
						}

						// No need to test further if any operation failed
						if (!Result.bCanDrop)
						{
							break;
						}
					}
						}
					}

			if (Result.bCanDrop)
			{
				ValidDropOperation = Operation.Get();
				}
			else if (Result.Hint.IsEmpty())
			{
				Result.Hint = LOCTEXT("InvalidDropOp", "Invalid drop operation.");
			}

			TedsTableViewerRow_Private::UpdateOperationDecorator(*Operation, MoveTemp(Result));
		}
	}

	void STedsTableViewerRow::HandleOnDragLeave(const FDragDropEvent& DragDropEvent)
	{
		TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
		ensureMsgf(!ValidDropOperation || ValidDropOperation == Operation.Get(), TEXT("Expected to leave correct operation."));

		if (Operation)
			{
			if (ValidDropOperation == Operation.Get())
				{
				ValidDropOperation = nullptr;
			}

			TedsTableViewerRow_Private::UpdateOperationDecorator(*Operation, {});
		}
	}

	FReply STedsTableViewerRow::HandleOnAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TableViewerItemPtr InItem)
	{
		TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
		ensureMsgf(!ValidDropOperation || ValidDropOperation == Operation.Get(), TEXT("Expected to drop correct operation."));

		if (ValidDropOperation && ValidDropOperation == Operation.Get())
		{
			ValidDropOperation = nullptr;

		if (ICoreProvider* Storage = TableViewerModel->GetDataStorageInterface())
		{
			if (UDropOperationsFactory* DropFactory = Storage->FindFactory<UDropOperationsFactory>())
			{
						RowHandle TargetRow = Item;

					FRowHandleArray DraggedRows;
					UE::Editor::DataStorage::DragAndDrop::GetRowsFromData(DraggedRows, *Operation);
					for (RowHandle SourceRow : DraggedRows.GetRows())
						{
							FScopedRow InputRow = DropFactory->CreateInputRowScoped(TargetRow, SourceRow, false);
						(void)DropFactory->Apply(InputRow.GetRow());
						}
						return FReply::Handled();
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

		FName PrimaryColumName = TableViewerModel->GetPrimaryColumnName();
		
		bool bShowExpanderArrow =
			PrimaryColumName.IsNone()
			? TableViewerModel->GetColumnIndex(ColumnName) == 0 // If there was no primary column specified, the expander shows up on the leftmost column
			: PrimaryColumName == ColumnName; // Otherwise it shows up on the primary column only
			
		if (bShowExpanderArrow)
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

	void SHierarchyViewerRow::SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle)
	{
		// Forward hierarchy data from parent widget (hierarchy viewer) to cell widget for convinient access
		if (const FHierarchyViewerDataColumn* Data = InStorage.GetColumn<FHierarchyViewerDataColumn>(ParentWidgetRowHandle))
		{
			InStorage.AddColumn(InUIRowHandle, FHierarchyViewerDataColumn{.HierarchyData = Data->HierarchyData });
		}
		
		STedsTableViewerRow::SetupWidgetColumns(InStorage, InUIRowHandle);
	}
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE
