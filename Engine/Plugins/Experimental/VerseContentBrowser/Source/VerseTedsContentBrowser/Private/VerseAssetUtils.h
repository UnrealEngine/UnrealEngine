// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "DataStorage/Handles.h"

namespace UE::Editor::DataStorage { class ICoreProvider; }

namespace VerseContentBrowser
{
	/**
	 * Returns the TEDS row of the asset shown for a Verse path row, or InvalidRowHandle if it has none.
	 * Finds the asset through rows made by other features:
	 * - TedsTypeInfo makes a type info row for each loaded UClass, such as the class of the entity prefab MyPrefab
	 * - The Verse module instance feature makes a value row for each object stored in a module-level constant, such as the
	 *   Verse texture object stored in MyTexture:texture
	 * - TedsAssetData makes an asset row for each asset, such as the MyPrefab Blueprint or the texture asset. A type info row
	 *   or a value row links to its asset row
	 * A class with no asset of its own takes the asset of its super class when that super class is a hidden generated base
	 */
	UE::Editor::DataStorage::RowHandle FindVerseAssetRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle VersePathRow);

	/**
	 * Returns the TEDS row of the asset shown for a field row, or InvalidRowHandle if it has none. For a caller which
	 * already knows that the row is a field row
	 */
	UE::Editor::DataStorage::RowHandle FindFieldAssetRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle FieldRow);

	/** Returns the asset data of the Verse asset of a Verse path row, or empty asset data if it has none */
	FAssetData FindVerseAssetData(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle VersePathRow);

	/**
	 * Returns true for a Verse path row which the Verse content source shows: not a function or an alias, a field only with a
	 * Verse asset, and a class unless it is the generated base of the class of an asset
	 */
	bool IsShownVersePathRow(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle VersePathRow);
} // namespace VerseContentBrowser
