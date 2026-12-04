// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetUtils.h"

#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "VerseFields/VerseFieldsAPI.h"

namespace VerseContentBrowser::Private
{
	/** Returns the asset row which TedsAssetData links to the type info row of VersePathRow, or InvalidRowHandle */
	static UE::Editor::DataStorage::RowHandle FindTypeAssetRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle VersePathRow)
	{
		using namespace UE::Editor::DataStorage;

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
} // namespace VerseContentBrowser::Private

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

	const RowHandle AssetRow = Private::FindTypeAssetRow(Storage, VersePathRow);
	if (Storage.IsRowAvailable(AssetRow))
	{
		return AssetRow;
	}
	// A class such as SM_Chair has no asset of its own: TedsAssetData links the asset to its hidden generated base SM_Chair_reflected.
	// The shown class takes the asset of that base
	const RowHandle SuperClassRow = GetVersePathSuperClassRow(Storage, VersePathRow).GetValueOr(FTedsRowHandle{});
	return Storage.IsRowAvailable(SuperClassRow) && !IsShownVersePathRow(Storage, SuperClassRow)
		? Private::FindTypeAssetRow(Storage, SuperClassRow)
		: InvalidRowHandle;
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

bool VerseContentBrowser::IsShownVersePathRow(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)
{
	using namespace UE::Editor::DataStorage;

	const EVersePathKind Kind = GetVersePathKind(Storage, Row).GetValueOr(EVersePathKind::Undetermined);
	// The view shows no function and no alias
	if (Kind == EVersePathKind::Function || Kind == EVersePathKind::Alias)
	{
		return false;
	}
	if (Kind == EVersePathKind::Field)
	{
		// A field with no Verse asset is hidden, such as a color of /Verse.org/Colors/NamedColors written in Verse code
		return Storage.IsRowAvailable(FindFieldAssetRow(Storage, Row));
	}
	if (Kind != EVersePathKind::Class)
	{
		return true;
	}

	// The generated base of the class made for an asset, such as M_Layer_reflected below M_Layer, is hidden, as in the Verse Class
	// Editor. That base is a Verse asset type with the asset of the class, an internal constructor and a super class without that
	// asset, such as material. A Blueprint class, such as the class of an entity prefab, has no Verse asset tag, so it shows
	const RowHandle TypeInfoRow = GetVersePathTypeInfoRow(Storage, Row).GetValueOr(FTedsRowHandle{});
	if (!Storage.IsRowAvailable(TypeInfoRow) || !Storage.HasColumns<FVerseAssetTag>(TypeInfoRow))
	{
		return true;
	}
	const RowHandle AssetRow = Private::FindTypeAssetRow(Storage, Row);
	// FindVersePathAccess only reads the row, but takes a mutable storage
	const TOptional<EVerseAccessLevel> ConstructAccess = FindVersePathAccess(const_cast<ICoreProvider&>(Storage), Row, EVersePathAccessSetting::Construct)
		.GetValueOr(TOptional<EVerseAccessLevel>());
	if (!Storage.IsRowAvailable(AssetRow) || ConstructAccess != EVerseAccessLevel::Internal)
	{
		return true;
	}
	const RowHandle SuperClassRow = GetVersePathSuperClassRow(Storage, Row).GetValueOr(FTedsRowHandle{});
	return Storage.IsRowAvailable(SuperClassRow) && Private::FindTypeAssetRow(Storage, SuperClassRow) == AssetRow;
}
