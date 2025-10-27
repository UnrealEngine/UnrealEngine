// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsDropOperationsColumns.h"

namespace UE::Editor::DataStorage::DragAndDrop::Helpers
{

/** Returns the value of the target column, if set. */
inline RowHandle GetTargetRow(const ICoreProvider& Storage, RowHandle InputRow)
{
	const FTargetColumn* Column = Storage.GetColumn<FTargetColumn>(InputRow);
	return Column ? Column->Value : InvalidRowHandle;
}

/** Returns the value of the source column, if set. */
inline RowHandle GetSourceRow(const ICoreProvider& Storage, RowHandle InputRow)
{
	const FSourceColumn* Column = Storage.GetColumn<FSourceColumn>(InputRow);
	return Column ? Column->Value : InvalidRowHandle;
}

/** Returns a pointer to the description text, if set.*/
inline FText* GetDescription(ICoreProvider& Storage, RowHandle InputRow)
{
	FDescriptionColumn* Column = Storage.GetColumn<FDescriptionColumn>(InputRow);
	return Column ? &Column->Value : nullptr;
}

/** Returns a the description text as a value. */
inline FText GetDescriptionValue(ICoreProvider& Storage, RowHandle InputRow)
{
	FText* Description = GetDescription(Storage, InputRow);
	return Description ? *Description : FText();
}

}
