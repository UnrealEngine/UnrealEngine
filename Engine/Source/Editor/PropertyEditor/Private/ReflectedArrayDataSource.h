// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "IVirtualArrayDataSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/FieldPath.h"

class FArrayProperty;
class FProperty;
class FPropertyNode;

/**
 * Default rows of a virtualized array, read through reflection.
 *
 * Struct elements get one column per editable member, anything else a single value column. Values are exported
 * straight from the array memory, so no property node is ever built for an element.
 */
class FReflectedArrayDataSource : public IVirtualArrayDataSource
{
public:
	explicit FReflectedArrayDataSource(const TSharedRef<FPropertyNode>& InArrayNode);

	//~ Begin IVirtualArrayDataSource Interface
	virtual int32 GetNumRows() const override;
	virtual void GetColumns(TArray<FVirtualArrayColumn>& OutColumns) const override;
	virtual FText GetCellText(int32 RowIndex, FName ColumnId) const override;
	virtual FString GetCellCopyText(int32 RowIndex, FName ColumnId) const override;
	//~ End IVirtualArrayDataSource Interface

private:
	/** Address of an element in the live array, or null once the element or the array is gone. */
	const uint8* GetElementData(int32 RowIndex, const FArrayProperty*& OutArrayProperty) const;

	FString ExportCellText(int32 RowIndex, FName ColumnId) const;

	TWeakPtr<FPropertyNode> ArrayNode;

	/** Struct member shown by each column. Empty when elements are shown whole in a single column. */
	TArray<TFieldPath<FProperty>> MemberProperties;
};
