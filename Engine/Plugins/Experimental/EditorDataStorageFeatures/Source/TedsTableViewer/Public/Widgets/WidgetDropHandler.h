// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "DragAndDrop/IWidgetDropHandler.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "Misc/Optional.h"

class UTypedElementSelectionSet;
class UDropOperationsFactory;
namespace UE::Editor::DataStorage
{
class ICoreProvider;
}

#define UE_API TEDSTABLEVIEWER_API

namespace UE::Editor
{

class FWidgetDropHandler : public IWidgetDropHandler
{
public:
	struct FDropResult
	{
		bool  bCanDrop = false;
		FText Tooltip  = FText();
	};

protected:
	struct FDropEntry
	{
		DataStorage::RowHandle InputRow;
		DataStorage::RowHandle OperationRow;
	};

	enum class EUpdateInput
	{
		NoChanges,
		ResetOperations,
	};

public:
	UE_API FWidgetDropHandler(TWeakObjectPtr<UTypedElementSelectionSet> SelectionSet);
	UE_API virtual ~FWidgetDropHandler() override;

	UE_API virtual bool                OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	UE_API virtual FReply              OnDragOver(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	UE_API virtual bool                OnDragLeave(const FDragDropEvent& InputEvent) override;
	UE_API virtual FReply              OnDrop(const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
	UE_API virtual FDragDropOperation* GetCurrentOperation() const override;

protected:
	/** Creates input rows for the given drag&drop input event. */
	UE_API virtual bool PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem, const FDragDropOperation& Operation);
	/** Creates input rows for the given drag&drop input event. */
	UE_API virtual bool PrepareInput(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem, DataStorage::FRowHandleArrayView SourceRows);
	/** Finds suitable operations for the given input rows and sets 'bIsValidDrop'. */
	UE_API virtual FDropResult ResetOperations(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem);
	/** Updates all input rows for the updated input parameters. May also set status vars like 'bIsValidDrop'. */
	UE_API virtual EUpdateInput UpdateInput(DataStorage::ICoreProvider& Storage, const FGeometry& Geometry, const FDragDropEvent& InputEvent);

	UE_API virtual FDropResult Start(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent, FDragDropOperation& Operation);
	UE_API virtual TOptional<FDropResult> Update(DataStorage::ICoreProvider& Storage, UDropOperationsFactory& DropSystem, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent);
	UE_API virtual void Stop(DataStorage::ICoreProvider& Storage);
	UE_API virtual void Drop(DataStorage::ICoreProvider& Storage);

	UE_API virtual void UpdateOperationDecorator(FDragDropOperation& Operation, TOptional<FDropResult> Result) const;

protected:
	TWeakObjectPtr<UTypedElementSelectionSet> SelectionSet;

	FDragDropOperation* CurrentOperation;
	TArray<FDropEntry>  DropEntries;
	bool                bIsValidDrop;
};

}

#undef UE_API