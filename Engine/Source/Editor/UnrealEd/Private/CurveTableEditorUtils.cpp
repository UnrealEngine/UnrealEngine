// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CurveTableEditorUtils.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "ScopedTransaction.h"
#include "Templates/SharedPointer.h"

#define LOCTEXT_NAMESPACE "CurveTableEditorUtils"

FCurveTableEditorUtils::FCurveTableEditorManager& FCurveTableEditorUtils::FCurveTableEditorManager::Get()
{
	static TSharedRef< FCurveTableEditorManager > EditorManager(new FCurveTableEditorManager());
	return *EditorManager;
}

void FCurveTableEditorUtils::BroadcastPreChange(UCurveTable* CurveTable, ECurveTableChangeInfo Info)
{
	FCurveTableEditorManager::Get().PreChange(CurveTable, Info);
}

void FCurveTableEditorUtils::BroadcastPostChange(UCurveTable* CurveTable, ECurveTableChangeInfo Info)
{
	FCurveTableEditorManager::Get().PostChange(CurveTable, Info);
}

bool FCurveTableEditorUtils::MoveRows(UCurveTable* CurveTable, TConstArrayView<FName> RowNames, FName AnchorRowName, ERowInsertPosition InsertPosition)
{
	if (!CurveTable)
	{
		return false;
	}

	TSet<FName> RowNamesToMove;
	RowNamesToMove.Reserve(RowNames.Num());
	for (const FName& RowName : RowNames)
	{
		RowNamesToMove.Add(RowName);
	}

	if (RowNamesToMove.Contains(AnchorRowName))
	{
		return false;
	}

	TArray<FName> CurrentRowNames;
	CurveTable->GetRowMap().GenerateKeyArray(CurrentRowNames);

	TArray<FName> MovedRowNames;
	TArray<FName> NewRowNames;
	NewRowNames.Reserve(CurrentRowNames.Num());
	for (const FName& RowName : CurrentRowNames)
	{
		if (RowNamesToMove.Contains(RowName))
		{
			MovedRowNames.Add(RowName);
		}
		else
		{
			NewRowNames.Add(RowName);
		}
	}

	const int32 AnchorIndex = NewRowNames.IndexOfByKey(AnchorRowName);
	if (MovedRowNames.IsEmpty() || AnchorIndex == INDEX_NONE)
	{
		return false;
	}

	NewRowNames.Insert(MovedRowNames, InsertPosition == ERowInsertPosition::Before ? AnchorIndex : AnchorIndex + 1);

	if (NewRowNames == CurrentRowNames)
	{
		return true;
	}

	const FScopedTransaction Transaction(LOCTEXT("MoveCurveTableRows", "Move Curves"));

	BroadcastPreChange(CurveTable, ECurveTableChangeInfo::RowList);

	CurveTable->SetFlags(RF_Transactional);
	CurveTable->Modify();
	CurveTable->SetRowOrder(NewRowNames);

	// Composite curve tables rebuild their rows from this table when it tells them it changed
	CurveTable->OnCurveTableChanged().Broadcast();

	BroadcastPostChange(CurveTable, ECurveTableChangeInfo::RowList);

	return true;
}

#undef LOCTEXT_NAMESPACE
