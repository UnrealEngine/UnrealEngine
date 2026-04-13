// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanPipelineBuiltDataCollection.h"

#define UE_API METAHUMANCHARACTERPALETTE_API

namespace UE::MetaHuman::UnpackUtilities
{

/**
 * Returns a set of objects that are referenced from the given USTRUCT instance and have 
 * TopLevelAsset as their Outer.
 * 
 * This is used to find generated assets that are subobjects of a MetaHuman Collection or Instance.
 * 
 * If bRecursive is true, references from objects (including those not under TopLevelAsset) will be 
 * recursively followed until all referenced objects have been found.
 * 
 * If bRecursive is false, only objects referenced from the USTRUCT will be included in the results.
 * 
 * In all cases, only the objects with TopLevelAsset as their Outer will be in the returned set.
 */
UE_API TSet<UObject*> GetDirectSubobjectsOfTopLevelAssetFromStruct(
	TNotNull<const UScriptStruct*> StructType, 
	TNotNull<const void*> StructMemory, 
	TNotNull<const UObject*> TopLevelAsset, 
	bool bRecursive);

/**
 * Returns a set of objects that are referenced from the given root objects and have 
 * TopLevelAsset as their Outer.
 * 
 * This is used to find generated assets that are subobjects of a MetaHuman Collection or Instance.
 * 
 * If bRecursive is true, references from objects (including those not under TopLevelAsset) will be 
 * recursively followed until all referenced objects have been found.
 * 
 * If bRecursive is false, only objects referenced from the root objects will be included in the 
 * results.
 * 
 * In all cases, only the objects with TopLevelAsset as their Outer will be in the returned set.
 */
UE_API TSet<UObject*> GetDirectSubobjectsOfTopLevelAssetFromRoots(const TArray<UObject*>& RootObjects, TNotNull<const UObject*> TopLevelAsset, bool bRecursive);

/**
 * Returns a set of objects that are referenced from the given root objects and are in
 * TopLevelAsset's outer chain (i.e. subobjects at any nesting depth).
 *
 * If bRecursive is true, references from objects (including those not under TopLevelAsset) will be
 * recursively followed until all referenced objects have been found.
 *
 * If bRecursive is false, only objects referenced from the root objects will be included in the
 * results.
 */
UE_API TSet<UObject*> GetAllSubobjectsOfTopLevelAssetFromRoots(const TArray<UObject*>& RootObjects, TNotNull<const UObject*> TopLevelAsset, bool bRecursive);

/**
 * Returns the set of objects in TopLevelAsset's package that are not referenced (directly or
 * indirectly) from the principal asset of that package.
 *
 * TopLevelAsset must be a top level asset (i.e. its direct outer must be a UPackage).
 *
 * This is useful for finding orphaned subobjects that are no longer needed.
 */
UE_API TSet<UObject*> GetUnreferencedObjectsInPackage(TNotNull<const UObject*> TopLevelAsset);

/**
 * Finds all unreferenced objects in TopLevelAsset's package and marks them as RF_Transient
 * to prevent them from being saved with the package.
 *
 * TopLevelAsset must be a top level asset (i.e. its direct outer must be a UPackage).
 */
UE_API void MarkUnreferencedObjectsInPackageAsTransient(TNotNull<const UObject*> TopLevelAsset);

/**
 * Attempt to move the given object out of TopLevelAsset's package and into its own package as a 
 * standalone asset.
 * 
 * InOutAssetPackageName must be set to the suggested package name that the new asset will be 
 * unpacked to. If there is a name conflict, TryUnpackObject will adjust the name to make it 
 * suitable.
 * 
 * If the function succeeds, InOutAssetPackageName will be set to the name of the actual package
 * that the asset was unpacked to.
 * 
 * OutUnpackedAssetPaths should be a set shared by all unpacking operations for the same top level
 * asset, to ensure that different assets don't overwrite each other as they're unpacked.
 */
UE_API bool TryUnpackObject(
	TNotNull<UObject*> Object,
	TNotNull<const UObject*> TopLevelAsset,
	FString& InOutAssetPackageName,
	TSet<FString>& OutUnpackedAssetPaths);

/**
 * Uses the metadata from the given item's built data to unpack the item's assets to their 
 * preferred locations.
 * 
 * TryUnpackObjectDelegate will be called to do the actual unpacking.
 */
UE_API bool TryUnpackItemAssetsFromMetaData(
	const FMetaHumanPaletteItemPath& BaseItemPath,
	FMetaHumanPipelineBuiltDataCollectionMutableView ItemBuiltData,
	const FString& UnpackFolder,
	const UMetaHumanCharacterEditorPipeline::FTryUnpackObjectDelegate& TryUnpackObjectDelegate);

} // namespace UE::MetaHuman::UnpackUtilities

#undef UE_API

#endif // WITH_EDITOR

