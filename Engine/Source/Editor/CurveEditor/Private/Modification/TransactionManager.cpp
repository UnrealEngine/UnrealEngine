// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modification/TransactionManager.h"

#include "CurveEditorTransactionObject.h"
#include "ScopedTransaction.h"
#include "Misc/ITransaction.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::CurveEditor
{
FTransactionManager::FTransactionManager(TWeakPtr<FCurveEditor> InCurveEditor)
	: DummyTransactionObject(NewObject<UCurveEditorTransactionObject>(GetTransientPackage(), UCurveEditorTransactionObject::StaticClass(), NAME_None, RF_Transient | RF_Transactional))
{
	DummyTransactionObject->OwningCurveEditor = MoveTemp(InCurveEditor);
}
	
void FTransactionManager::AppendChange(UObject* InObject, TUniquePtr<FCurveEditorCommandChange> InChange, const FText& InDescription) const
{
	FScopedTransaction Transaction(InDescription);
	if (GUndo // GUndo can be reset by external systems, e.g. during world tear down.
		&& ensure(InChange))
	{
		GUndo->StoreUndo(InObject, MoveTemp(InChange));
		OnCommandAppendedDelegate.Broadcast();
	}
}
	
void FTransactionManager::AppendChange(TUniquePtr<FCurveEditorCommandChange> InChange, const FText& InDescription) const
{
	AppendChange(DummyTransactionObject, MoveTemp(InChange), InDescription);
}

void FTransactionManager::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(DummyTransactionObject);
}

FString FTransactionManager::GetReferencerName() const
{
	return TEXT("FTransactionManager");
}
}

