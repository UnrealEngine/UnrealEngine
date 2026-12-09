// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::DataStorage::Sorters
{
	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	TPropertySorterBase<SortType, CompareType, PropertyType>::TPropertySorterBase(
		TWeakObjectPtr<const UScriptStruct> ColumnType, const PropertyType* Property)
		: ColumnType(MoveTemp(ColumnType))
		, Property(Property)
	{
		// Generated sorters have no type of their own to be named after, so the column and property they were generated from
		// stand in for one. Built once here rather than per call because both are fixed for the sorter's lifetime.
		if (const UScriptStruct* Column = this->ColumnType.Get(); Column != nullptr && Property != nullptr)
		{
			Identifier = FName(*FString::Printf(TEXT("Property.%s.%s"), *Column->GetName(), *Property->GetName()));
		}

		checkf(!Identifier.IsNone(), TEXT("A property sorter was built without a column and property to name it after."));
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	int32 TPropertySorterBase<SortType, CompareType, PropertyType>::Compare(
		const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const
	{
		if (const UScriptStruct* Column = ColumnType.Get())
		{
			const CompareType* LeftValue = GetValue(Storage, Column, Left);
			const CompareType* RightValue = GetValue(Storage, Column, Right);

			return (LeftValue && RightValue)
				? Compare(*LeftValue, *RightValue)
				: ((LeftValue == nullptr) - (RightValue == nullptr));
		}
		return 0;
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	FPrefixInfo TPropertySorterBase<SortType, CompareType, PropertyType>::CalculatePrefix(
		const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const
	{
		if (const UScriptStruct* Column = ColumnType.Get())
		{
			if (const void* Data = Storage.GetColumnData(Row, Column))
			{
				if (const CompareType* Value = Property->template ContainerPtrToValuePtr<CompareType>(Data))
				{
					return CalculatePrefix(*Value, ByteIndex);
				}
			}
		}
		return FPrefixInfo{};
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	int32 TPropertySorterBase<SortType, CompareType, PropertyType>::CachedCompare(
		const ICoreProvider& Storage, RowHandle Left, FScratchEntry LeftScratch, RowHandle Right, FScratchEntry RightScratch) const
	{
		checkf(false, TEXT("A sorter without a scratch type is only ever compared through the version that takes no scratch."));
		return 0;
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	FPrefixInfo TPropertySorterBase<SortType, CompareType, PropertyType>::CachedCalculatePrefix(
		const ICoreProvider& Storage, RowHandle Row, FScratchEntry Scratch, uint32 ByteIndex) const
	{
		checkf(false, TEXT("A sorter without a scratch type only ever calculates prefixes through the version that takes no scratch."));
		return FPrefixInfo{};
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	const UScriptStruct* TPropertySorterBase<SortType, CompareType, PropertyType>::GetScratchType() const
	{
		return nullptr;
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	void TPropertySorterBase<SortType, CompareType, PropertyType>::CacheRows(
		const ICoreProvider& Storage, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch) const
	{
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	FColumnSorterInterface::ESortType TPropertySorterBase<SortType, CompareType, PropertyType>::GetSortType() const
	{
		return SortType;
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	FText TPropertySorterBase<SortType, CompareType, PropertyType>::GetShortName() const
	{
		// The property is part of the column type, so if the column type is valid then the property pointer is save to use.
		return ColumnType.IsValid() ? Property->GetDisplayNameText() : FText::GetEmpty();
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	FName TPropertySorterBase<SortType, CompareType, PropertyType>::GetIdentifier() const
	{
		return Identifier;
	}

	template<FColumnSorterInterface::ESortType SortType, typename CompareType, typename PropertyType>
	const CompareType* TPropertySorterBase<SortType, CompareType, PropertyType>::GetValue(
		const ICoreProvider& Storage, const UScriptStruct* Column, RowHandle Row) const
	{
		if (const void* Data = Storage.GetColumnData(Row, Column))
		{
			return Property->template ContainerPtrToValuePtr<CompareType>(Data);
		}
		return nullptr;
	}
} // namespace UE::Editor::DataStorage::Sorters