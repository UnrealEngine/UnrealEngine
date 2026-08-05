// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"

class UClass;

namespace UE::Editor::AssetData
{
	/** Returns the soft path of the asset backing the given Verse type, or a null path if it has none. */
	using FVerseTypeAssetPathResolver = TFunction<FSoftObjectPath(const UClass&)>;

	/**
	 * Registers a base type whose subtypes are Verse classes backed by an asset.
	 *
	 * BaseType and each of its subtypes get a VerseTypeAsset relation from their type row to the TEDS row of the asset reported by Resolver,
	 * provided the class has a type row in TEDS and Resolver returns a non-null path. 
	 * The relation is deferred until the asset row exists when it is not in TEDS yet; there is no timeout, 
	 * so a path that never appears in TEDS (e.g. a deleted or renamed asset) leaves the relation pending for the lifetime of the type row.
	 */
	TEDSASSETDATA_API void RegisterVerseTypeAssetRelationProvider(TNotNull<const UClass*> BaseType, FVerseTypeAssetPathResolver Resolver);

	/**
	 * Removes the provider(s) previously registered for BaseType. Call before the registering module shuts down.
	 */
	TEDSASSETDATA_API void UnregisterVerseTypeAssetRelationProvider(TNotNull<const UClass*> BaseType);

	void InitVerseTypeAssetRelations();

	void ShutdownVerseTypeAssetRelations();
} // namespace UE::Editor::AssetData
