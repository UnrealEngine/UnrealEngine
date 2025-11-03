// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/WidgetDropHandler.h"

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Input/DragAndDrop.h"
#include "ScopedTransaction.h"
#include "TedsDropOperations.h"
#include "TedsOperationsColumns.h"

#define LOCTEXT_NAMESPACE "WidgetDropHandler"

namespace UE::Editor
{

namespace WidgetDropHandler_Private
{
	static void SelectRows(DataStorage::ICoreProvider& Storage, UTypedElementSelectionSet& SelectionSet, DataStorage::FRowHandleArray RowsToSelect)
	{
		using namespace UE::Editor::DataStorage;

		if (RowsToSelect.IsEmpty())
		{
			return;
		}
		
		// Select next tick, so that all columns have been set and updated.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Storage = &Storage, SelectionSet = TWeakObjectPtr(&SelectionSet), RowsToSelect = MoveTemp(RowsToSelect)](float)
			{
				if (TStrongObjectPtr<UTypedElementSelectionSet> SelectionSetPin = SelectionSet.Pin())
				{
					TArray<FTypedElementHandle> Elements;
					Elements.Reserve(RowsToSelect.Num());
					for (RowHandle Row : RowsToSelect.GetRows())
					{
						Compatibility::FTypedElementColumn* Column = Storage->GetColumn<Compatibility::FTypedElementColumn>(Row);
						if (!Column || !Column->Handle)
						{
							continue;
						}
						
						Elements.Add(Column->Handle);
					}
					SelectionSetPin->SetSelection(Elements, {});
				}
				return false;
			}));
	}
}

FWidgetDropHandler::FWidgetDropHandler(TWeakObjectPtr<UTypedElementSelectionSet> SelectionSet)
	: SelectionSet(MoveTemp(SelectionSet))
	, CurrentOperation(nullptr)
	, bIsValidDrop(false)
{
}

FWidgetDropHandler::~FWidgetDropHandler()
{
}

bool FWidgetDropHandler::OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;
	
	if (TSharedPtr<FDragDropOperation> Operation = InputEvent.GetOperation())
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (UDropOperationsFactory* DropSystem = Storage->FindFactory<UDropOperationsFactory>())
			{
				FDropResult Result = Start(*Storage, *DropSystem, Geometry, InputEvent, *Operation);
				UpdateOperationDecorator(*Operation, Result);
				return true;
			}
		}
	}
	return false;
}

FReply FWidgetDropHandler::OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<FDragDropOperation> Operation = InputEvent.GetOperation();
	if (Operation && CurrentOperation == Operation.Get())
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (UDropOperationsFactory* DropSystem = Storage->FindFactory<UDropOperationsFactory>())
			{
				if (TOptional<FDropResult> Result = Update(*Storage, *DropSystem, Geometry, InputEvent))
				{
					// Only update for changes.
					UpdateOperationDecorator(*Operation, Result);
				}
			}
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

bool FWidgetDropHandler::OnDragLeave(const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<FDragDropOperation> Operation = InputEvent.GetOperation();
	if (Operation && CurrentOperation == Operation.Get())
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			Stop(*Storage);
			UpdateOperationDecorator(*Operation, {});
		}
		return true;
	}
	return false;
}

FReply FWidgetDropHandler::OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;

	TSharedPtr<FDragDropOperation> Operation = InputEvent.GetOperation();
	if (Operation && CurrentOperation == Operation.Get())
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage && bIsValidDrop)
		{
			Drop(*Storage);
			UpdateOperationDecorator(*Operation, {});
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FDragDropOperation* FWidgetDropHandler::GetCurrentOperation() const
{
	return CurrentOperation;
}

bool FWidgetDropHandler::PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem, const FDragDropOperation& Operation)
{
	using namespace UE::Editor::DataStorage;
	
	FRowHandleArray SourceRows;
	DragAndDrop::GetRowsFromData(SourceRows, Operation);
	SourceRows.Remove(InvalidRowHandle);
	
	return PrepareInput(Storage, DropSystem, SourceRows.GetRows());
}

bool FWidgetDropHandler::PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem,
	DataStorage::FRowHandleArrayView SourceRows)
{
	using namespace UE::Editor::DataStorage;
	checkf(DropEntries.IsEmpty(), TEXT("Expected previous operation to be cleared."));
	
	TableHandle Table = DropSystem.GetInputTable();
	if (Table == InvalidTableHandle)
	{
		return false;
	}

	const RowHandle* SourceRowPtr = SourceRows.begin();
	DropEntries.Reserve(SourceRows.Num());
	Storage.BatchAddRow(Table, SourceRows.Num(), [this, &Storage, &SourceRowPtr](RowHandle InputRow)
		{
			if (InputRow != InvalidRowHandle)
			{
				Storage.AddColumn(InputRow, DragAndDrop::FSourceColumn{ .Value = *SourceRowPtr++ });
				DropEntries.Add(FDropEntry{ .InputRow = InputRow });
			}
		});

	return true;
}

FWidgetDropHandler::FDropResult FWidgetDropHandler::ResetOperations(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem)
{
	using namespace UE::Editor::DataStorage;

	FDropResult Result;
	for (FDropEntry& Entry : DropEntries)
	{
		Entry.OperationRow = DropSystem.Test(Entry.InputRow);
		Result = FDropResult{
			.bCanDrop = Entry.OperationRow != InvalidRowHandle,
			.Tooltip = DragAndDrop::Helpers::GetDescriptionValue(Storage, Entry.InputRow),
		};

		if (!Result.bCanDrop)
		{
			break;
		}
	}

	bIsValidDrop = Result.bCanDrop;
	if (!Result.bCanDrop && Result.Tooltip.IsEmpty())
	{
		Result.Tooltip = LOCTEXT("Drop_Unsupported", "Drop operation is unsupported.");
	}
	return Result;
}

FWidgetDropHandler::EUpdateInput FWidgetDropHandler::UpdateInput(DataStorage::ICoreProvider& Storage, const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	return EUpdateInput::NoChanges;
}

FWidgetDropHandler::FDropResult FWidgetDropHandler::Start(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem,
	const FGeometry& Geometry, const FDragDropEvent& InputEvent, FDragDropOperation& Operation)
{
	using namespace UE::Editor::DataStorage;

	if (CurrentOperation)
	{
		Stop(Storage);
	}
	
	CurrentOperation = &Operation;
	
	if (!PrepareInput(Storage, DropSystem, Operation))
	{
		Stop(Storage);
		return FDropResult{bIsValidDrop = false};
	}
	(void)UpdateInput(Storage, Geometry, InputEvent);
	FDropResult Result = ResetOperations(Storage, DropSystem);

	
	return Result;
}

TOptional<FWidgetDropHandler::FDropResult> FWidgetDropHandler::Update(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem,
	const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;
	check(CurrentOperation != nullptr);

	EUpdateInput Result = UpdateInput(Storage, Geometry, InputEvent);
	if (Result == EUpdateInput::ResetOperations)
	{
		return ResetOperations(Storage, DropSystem);
	}	
	return {};
}
	
void FWidgetDropHandler::Stop(DataStorage::ICoreProvider& Storage)
{
	using namespace UE::Editor::DataStorage;
	check(CurrentOperation != nullptr);

	CurrentOperation = nullptr;
	bIsValidDrop = false;

	FRowHandleArray InputRows;
	InputRows.Reserve(DropEntries.Num());
	for (FDropEntry& Entry : DropEntries)
	{
		InputRows.Add(Entry.InputRow);
	}	
	Storage.BatchRemoveRows(InputRows.GetRows());
	DropEntries.Empty();
}

void FWidgetDropHandler::Drop(DataStorage::ICoreProvider& Storage)
{
	using namespace UE::Editor::DataStorage;
	check(bIsValidDrop);

	FRowHandleArray RowsToSelect;
	{
		FScopedTransaction Transaction(LOCTEXT("Drop_Transaction", "Drop"));
		for (const FDropEntry& Entry : DropEntries)
		{
			const Operations::FApplyColumn* Column = Storage.GetColumn<Operations::FApplyColumn>(Entry.OperationRow);
			if (Column && Column->Callback)
			{
				if (TOptional<Operations::FResult> Result = Column->Callback(Storage, Entry.InputRow))
				{
					RowsToSelect.Append(Result->Created.GetRows());
				}
			}
		}
	}
	
	Stop(Storage);

	if (UTypedElementSelectionSet* SelectionSetPtr = SelectionSet.Get())
	{
		WidgetDropHandler_Private::SelectRows(Storage, *SelectionSetPtr, MoveTemp(RowsToSelect));
	}
}

void FWidgetDropHandler::UpdateOperationDecorator(FDragDropOperation& Operation, TOptional<FDropResult> Result) const
{
	Operation.SetDecoratorVisibility(true);
	if (Operation.IsOfType<FDecoratedDragDropOp>())
	{
		static constexpr TCHAR BrushName_Ok[] = TEXT("Graph.ConnectorFeedback.OK");
		static constexpr TCHAR BrushName_Error[] = TEXT("Graph.ConnectorFeedback.Error");
		FDecoratedDragDropOp& DecoratedOp = static_cast<FDecoratedDragDropOp&>(Operation);
		if (Result)
		{
			DecoratedOp.SetToolTip(Result->Tooltip, FAppStyle::GetBrush(Result->bCanDrop ? BrushName_Ok : BrushName_Error));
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

#undef LOCTEXT_NAMESPACE
