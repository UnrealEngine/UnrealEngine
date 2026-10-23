// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "DataStorage/CommonTypes.h"
#include "Templates/Function.h"

class UStruct;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
} // namespace UE::Editor::DataStorage

// The rule deciding which rows a Verse asset picker may select, shared by the picker list and the widgets that accept assets outside of it.
// RowFilter is the picker's own extra condition; an unset filter accepts every row.
namespace UE::Editor::AssetData::VerseAssetSelection
{
	// True when the row is the base type's row or reaches it through TypeInheritsFrom objects.
	TEDSASSETDATA_API bool IsInHierarchy(const DataStorage::ICoreProvider& Storage, const UStruct* BaseType, DataStorage::RowHandle Row);

	// An asset-backed row inside the hierarchy that passes the row filter.
	TEDSASSETDATA_API bool IsSelectable(const DataStorage::ICoreProvider& Storage, const UStruct* BaseType, DataStorage::RowHandle Row, const TFunction<bool(DataStorage::RowHandle)>& RowFilter = {});

	// The first selectable row referring to the asset row; several candidates can share the asset.
	TEDSASSETDATA_API DataStorage::RowHandle ResolveForAsset(const DataStorage::ICoreProvider& Storage, const UStruct* BaseType, DataStorage::RowHandle AssetRow, const TFunction<bool(DataStorage::RowHandle)>& RowFilter = {});
} // namespace UE::Editor::AssetData::VerseAssetSelection
