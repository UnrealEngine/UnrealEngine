// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/Pickers/VerseTypePicker/VerseAssetSelectionUtils.h"

#include "TedsAssetDataColumns.h"

#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::Editor::AssetData::VerseAssetSelection
{
	using namespace UE::Editor::DataStorage;

	static RowHandle FindBaseRow(const ICoreProvider& Storage, const UStruct* BaseType)
	{
		return BaseType ? Storage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(BaseType)) : InvalidRowHandle;
	}

	static bool IsSelectableBelow(const ICoreProvider& Storage, RelationTypeHandle InheritsFrom, RowHandle BaseRow, RowHandle Row)
	{
		return Storage.HasColumns<FVerseAssetTag>(Row)
			&& Storage.IsRowAvailable(BaseRow)
			&& Storage.IsDescendantOf(InheritsFrom, Row, BaseRow, /*bIncludeSelf=*/true);
	}

	bool IsInHierarchy(const ICoreProvider& Storage, const UStruct* BaseType, RowHandle Row)
	{
		const RowHandle BaseRow = FindBaseRow(Storage, BaseType);
		const RelationTypeHandle Relation = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		return Storage.IsRowAvailable(BaseRow) && Storage.IsRowAvailable(Row) && Storage.IsDescendantOf(Relation, Row, BaseRow, /*bIncludeSelf=*/true);
	}

	bool IsSelectable(const ICoreProvider& Storage, const UStruct* BaseType, RowHandle Row, const TFunction<bool(RowHandle)>& RowFilter)
	{
		return IsSelectableBelow(Storage, Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName), FindBaseRow(Storage, BaseType), Row)
			&& (!RowFilter || RowFilter(Row));
	}

	RowHandle ResolveForAsset(const ICoreProvider& Storage, const UStruct* BaseType, RowHandle AssetRow, const TFunction<bool(RowHandle)>& RowFilter)
	{
		const RelationTypeHandle Relation = Storage.FindRelationType(VerseTypeAssetRelationName);
		if (!Storage.IsValidRelationType(Relation) || !Storage.IsRowAvailable(AssetRow))
		{
			return InvalidRowHandle;
		}

		const RelationTypeHandle InheritsFrom = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		const RowHandle BaseRow = FindBaseRow(Storage, BaseType);
		if (!Storage.IsRowAvailable(BaseRow))
		{
			return InvalidRowHandle;
		}

		// Several selectable subjects can share an asset; the first one stands for the asset until a preference rule exists.
		RowHandle Result = InvalidRowHandle;
		Storage.ForEachRelationSubject(Relation, AssetRow, [&Storage, InheritsFrom, BaseRow, &RowFilter, &Result](RowHandle Subject)
			{
				if (Result == InvalidRowHandle && IsSelectableBelow(Storage, InheritsFrom, BaseRow, Subject) && (!RowFilter || RowFilter(Subject)))
				{
					Result = Subject;
				}
			});
		return Result;
	}
} // namespace UE::Editor::AssetData::VerseAssetSelection
