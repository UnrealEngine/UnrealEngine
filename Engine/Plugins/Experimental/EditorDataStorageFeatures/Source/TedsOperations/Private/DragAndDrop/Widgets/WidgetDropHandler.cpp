// Copyright Epic Games, Inc. All Rights Reserved.

#include "DragAndDrop/Widgets/WidgetDropHandler.h"

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "DragAndDrop/TedsDragDropOpUtility.h"
#include "Elements/Columns/TypedElementHandleColumn.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Input/DragAndDrop.h"
#include "ScopedTransaction.h"
#include "TedsOperationInput.h"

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
			if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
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
			if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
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
			if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
			{
				Stop(*Storage, *DropSystem);
				UpdateOperationDecorator(*Operation, {});
			}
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
			if (UDropOperationSystem* DropSystem = Storage->FindFactory<UDropOperationSystem>())
			{
				Drop(*Storage, *DropSystem, Geometry, InputEvent);
				UpdateOperationDecorator(*Operation, {});
			}
		}
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FDragDropOperation* FWidgetDropHandler::GetCurrentOperation() const
{
	return CurrentOperation;
}

bool FWidgetDropHandler::PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, const FDragDropOperation& Operation)
{
	using namespace UE::Editor::DataStorage;
	
	FRowHandleArray SourceRows;
	DragAndDrop::GetRowsFromData(SourceRows, Operation);
	SourceRows.Remove(InvalidRowHandle);
	
	return PrepareInput(Storage, DropSystem, SourceRows.GetRows());
}

bool FWidgetDropHandler::PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem,
	DataStorage::FRowHandleArrayView SourceRows)
{
	using namespace UE::Editor::DataStorage;
	checkf(InputRows.IsEmpty(), TEXT("Expected previous operation to be cleared."));

	return DropSystem.CreateInputRows(InputRows, SourceRows, InvalidRowHandle, true) && !InputRows.IsEmpty();
}

FWidgetDropHandler::FDropResult FWidgetDropHandler::ResetOperations(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Operations;

	// We only accept the drop if all input rows are valid.
	bIsValidDrop = DropSystem.Test(InputRows.GetRows()) == InputRows.Num();

	FText ToolTip;
	for (RowHandle InputRow : InputRows.GetRows())
	{
		// Find an error text when we failed and a success text if we succeeded.
		if (bIsValidDrop != Storage.HasColumns<FTestResultTag>(InputRow))
		{
			continue;
		}
		
		ToolTip = Utilities::GetDescription(Storage, InputRow);
		if (!ToolTip.IsEmpty())
		{
			break;
		}
	}
	
	if (!bIsValidDrop && ToolTip.IsEmpty())
	{
		ToolTip = LOCTEXT("Drop_Unsupported", "Drop operation is unsupported.");
	}
	
	return { bIsValidDrop, MoveTemp(ToolTip) };
}

FWidgetDropHandler::EUpdateParameters FWidgetDropHandler::UpdateParameters(DataStorage::ICoreProvider& Storage, const FGeometry& Geometry,
	const FDragDropEvent& InputEvent)
{
	return EUpdateParameters::NoChanges;
}

void FWidgetDropHandler::SetRowsFromParameters(DataStorage::ICoreProvider& Storage, DataStorage::FRowHandleArrayView Rows) const
{
}

FWidgetDropHandler::FDropResult FWidgetDropHandler::Start(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem,
                                                          const FGeometry& Geometry, const FDragDropEvent& InputEvent, FDragDropOperation& Operation)
{
	using namespace UE::Editor::DataStorage;

	if (CurrentOperation)
	{
		Stop(Storage, DropSystem);
	}
	
	CurrentOperation = &Operation;
	
	if (!PrepareInput(Storage, DropSystem, Operation))
	{
		Stop(Storage, DropSystem);
		return { false, LOCTEXT("Drop_Unsupported", "Drop operation is unsupported.") };
	}
	(void)UpdateParameters(Storage, Geometry, InputEvent);
	SetRowsFromParameters(Storage, InputRows.GetRows());
	return ResetOperations(Storage, DropSystem);
}

TOptional<FWidgetDropHandler::FDropResult> FWidgetDropHandler::Update(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem,
	const FGeometry& Geometry, const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;
	check(CurrentOperation != nullptr);

	EUpdateParameters Result = UpdateParameters(Storage, Geometry, InputEvent);
	if (Result == EUpdateParameters::ResetOperations)
	{
		SetRowsFromParameters(Storage, InputRows.GetRows()); // Only update the input rows when we need to.
		return ResetOperations(Storage, DropSystem);
	}	
	return {};
}
	
void FWidgetDropHandler::Stop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem)
{
	using namespace UE::Editor::DataStorage;
	check(CurrentOperation != nullptr);

	DropSystem.RemoveInputRows(InputRows.GetRows());
	
	InputRows.Empty();
	CurrentOperation = nullptr;
	bIsValidDrop = false;	
}

void FWidgetDropHandler::Drop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Operations;
	check(bIsValidDrop);

	// Update one last time.
	(void)UpdateParameters(Storage, Geometry, InputEvent);
	SetRowsFromParameters(Storage, InputRows.GetRows());
	{
		FScopedTransaction Transaction(LOCTEXT("Drop_Transaction", "Drop on widget."));
		(void)DropSystem.Apply(InputRows.GetRows());
	}

	UTypedElementSelectionSet* SelectionSetPtr = SelectionSet.Get();
	FRowHandleArray RowsToSelect;
	if (SelectionSetPtr)
	{
		RowsToSelect.Reserve(InputRows.Num());
		for (RowHandle InputRow : InputRows.GetRows())
		{
			if (const FResultColumn* Column = Storage.GetColumn<FResultColumn>(InputRow))
			{
				RowsToSelect.Append(Column->Value.Created.GetRows());
			}
		}
	}
	
	Stop(Storage, DropSystem);

	if (SelectionSetPtr)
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
