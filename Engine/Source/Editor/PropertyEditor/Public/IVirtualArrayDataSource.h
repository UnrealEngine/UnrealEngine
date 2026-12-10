// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

/** Describes one column of a virtualized array view. */
struct FVirtualArrayColumn
{
	FName Id;
	FText Label;

	/** Hidden columns can still be enabled from the column menu. */
	bool bVisibleByDefault = true;
};

/**
 * Supplies the contents of an array that is too large for the details panel to build a row per element.
 *
 * Arrays above the element threshold are shown as a virtualized table that only builds widgets for the rows on
 * screen. By default the table lists element values through reflection. A details customization can replace that by
 * attaching a data source to the array's row, which is how component specific layouts (for example splitting a
 * transform into columns) are presented. The table adds its own index column, so sources only describe the data.
 *
 * Values are pulled while rows are painted, so sources do not need to report value changes. Only a change to the set
 * of columns needs to be reported, through GetColumnsVersion.
 */
class IVirtualArrayDataSource
{
public:
	virtual ~IVirtualArrayDataSource() = default;

	virtual int32 GetNumRows() const = 0;

	/** Any change to the returned value makes the view query the columns again. */
	virtual uint32 GetColumnsVersion() const
	{
		return 0;
	}

	virtual void GetColumns(TArray<FVirtualArrayColumn>& OutColumns) const = 0;

	virtual FText GetCellText(int32 RowIndex, FName ColumnId) const = 0;

	/** Text placed on the clipboard for a cell. Defaults to the displayed text. */
	virtual FString GetCellCopyText(int32 RowIndex, FName ColumnId) const
	{
		return GetCellText(RowIndex, ColumnId).ToString();
	}
};
