// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// This file is also compiled into programs that do not link Engine. It may include only Core
// and CoreUObject.

#pragma once

#include "Serialization/StructuredArchive.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"

/**
 * How the rows of a data table go through an archive. Which struct the rows are values of, and
 * the memory of each row, stay with the caller.
 */
namespace UE::DataTableSerialization
{

/** Enters the rows of a table and serializes how many there are. */
inline FStructuredArchiveArray EnterRows(FStructuredArchiveSlot Slot, int32& NumRows)
{
	return Slot.EnterArray(NumRows);
}

/** Enters the next row of Rows, serializes its name and returns the slot of its value. */
inline FStructuredArchiveSlot EnterRow(FStructuredArchiveArray& Rows, FName& RowName)
{
	FStructuredArchiveRecord Row = Rows.EnterElement().EnterRecord();
	Row << SA_VALUE(TEXT("Name"), RowName);
	return Row.EnterField(TEXT("Value"));
}

/** Serializes the value of a row, a value of RowStruct at RowData. */
inline void SerializeRowValue(FStructuredArchiveSlot Slot, UScriptStruct* RowStruct, void* RowData)
{
	RowStruct->SerializeItem(Slot, RowData, nullptr);
}

} // UE::DataTableSerialization
