// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"

class UClass;
class UObject;
class UVerseAssetPtr;
struct FAssetData;

/** Class lookup and wrapper creation shared by Verse asset pickers and editor tools. */
namespace UE::VerseAssetsEditor
{
	/**
	 * Chooses the asset base class for the property's declared type.
	 * General types such as UObject use verse::asset; more specific asset types keep DeclaredClass.
	 */
	VERSEASSETSEDITOR_API UClass* GetVerseAssetBaseClass(UClass* DeclaredClass);

	/** Appends each base class and its subclasses to OutAllClasses without clearing the array. */
	VERSEASSETSEDITOR_API void ExpandVerseAssetBaseClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<UClass*>& OutAllClasses);

	/**
	 * Builds a lookup from each asset's path to its Verse wrapper class.
	 * Skips classes that do not specify an asset path.
	 */
	VERSEASSETSEDITOR_API TMap<FString, TObjectKey<UClass>> MakeAssetPathToVerseClassMap(TConstArrayView<UClass*> VerseAssetClasses);

	/**
	 * Finds a wrapper class for the selected asset.
	 * Uses the class mapped to its path, or the first compatible base class if no map entry exists.
	 *
	 * @param BaseClasses The Verse asset base classes accepted by the target property.
	 * @param AssetPathToVerseClass A lookup built by MakeAssetPathToVerseClassMap from BaseClasses and their subclasses.
	 * @return The matching class, or nullptr if no class matches or the mapped class is no longer available.
	 */
	VERSEASSETSEDITOR_API UClass* FindVerseAssetClass(
		const FAssetData& AssetData,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const TMap<FString, TObjectKey<UClass>>& AssetPathToVerseClass);

	/**
	 * Finds a wrapper class using the plain asset picker's rules for DeclaredClass.
	 * Builds a new class lookup map for each call.
	 */
	VERSEASSETSEDITOR_API UClass* FindVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass);

	/**
	 * Creates a wrapper of VerseAssetClass, owned by Outer, and sets its asset reference.
	 * Marks all properties as overridden when prefab override tracking is enabled.
	 * The caller is responsible for assigning the wrapper to the property.
	 *
	 * @param Initialize Called after the wrapper is created, before its asset path is set.
	 *                   Use this to set properties that can only be initialized at creation.
	 */
	VERSEASSETSEDITOR_API UVerseAssetPtr* NewVerseAsset(
		UObject* Outer,
		const UClass* VerseAssetClass,
		const FAssetData& AssetData,
		TFunctionRef<void(UVerseAssetPtr&)> Initialize);

	/** Convenience overload without the Initialize callback, for wrapper classes with nothing to set before the asset path. */
	VERSEASSETSEDITOR_API UVerseAssetPtr* NewVerseAsset(UObject* Outer, const UClass* VerseAssetClass, const FAssetData& AssetData);
}
