// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetUtils.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"

UE::Editor::DataStorage::RowHandle VerseContentBrowser::FindVerseAssetRow(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle VersePathRow)
{
	using namespace UE::Editor::DataStorage;

	// A field row reaches its asset through the value row of its module-level constant, and a class or interface row
	// through its type info row. The kind of the row picks the relation, because a value row keeps its link to a field row
	// which a recompile changed into a class, until the old value object is destroyed
	if (GetVersePathKind(Storage, VersePathRow).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Field)
	{
		return FindFieldAssetRow(Storage, VersePathRow);
	}

	const RelationTypeHandle VerseTypeAssetRelation = Storage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
	if (!Storage.IsValidRelationType(VerseTypeAssetRelation))
	{
		return InvalidRowHandle;
	}

	const RowHandle TypeInfoRow = GetVersePathTypeInfoRow(Storage, VersePathRow).GetValueOr(FTedsRowHandle{});
	if (!Storage.IsRowAvailable(TypeInfoRow))
	{
		return InvalidRowHandle;
	}

	const RowHandle AssetRow = Storage.GetRelationObject(VerseTypeAssetRelation, TypeInfoRow);
	return Storage.IsRowAvailable(AssetRow) ? AssetRow : InvalidRowHandle;
}

UE::Editor::DataStorage::RowHandle VerseContentBrowser::FindFieldAssetRow(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle FieldRow)
{
	using namespace UE::Editor::DataStorage;

	const RelationTypeHandle VerseTypeAssetRelation = Storage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
	const RelationTypeHandle FieldValueOfRelation = UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(Storage);
	if (!Storage.IsValidRelationType(VerseTypeAssetRelation)
		|| !Storage.IsValidRelationType(FieldValueOfRelation)
		|| !Storage.IsRowAvailable(FieldRow))
	{
		return InvalidRowHandle;
	}

	RowHandle AssetRow = InvalidRowHandle;
	Storage.ForEachRelationSubject(FieldValueOfRelation, FieldRow, [&Storage, VerseTypeAssetRelation, &AssetRow](RowHandle ValueRow)
	{
		const RowHandle ValueAssetRow = Storage.GetRelationObject(VerseTypeAssetRelation, ValueRow);
		if (Storage.IsRowAvailable(ValueAssetRow))
		{
			AssetRow = ValueAssetRow;
		}
	});
	return AssetRow;
}

FAssetData VerseContentBrowser::FindVerseAssetData(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	UE::Editor::DataStorage::RowHandle VersePathRow)
{
	const UE::Editor::DataStorage::RowHandle AssetRow = FindVerseAssetRow(Storage, VersePathRow);
	const FAssetDataColumn_Experimental* AssetDataColumn =
		Storage.IsRowAvailable(AssetRow) ? Storage.GetColumn<FAssetDataColumn_Experimental>(AssetRow) : nullptr;
	return AssetDataColumn ? AssetDataColumn->AssetData : FAssetData();
}
