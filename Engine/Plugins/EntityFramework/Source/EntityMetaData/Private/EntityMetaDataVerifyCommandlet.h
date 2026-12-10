// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Commandlets/Commandlet.h"

#include "EntityMetaDataVerifyCommandlet.generated.h"

/**
 * Checks that the entity metadata read from package headers is what loading produces. For each map of the list:
 * 1. reads the map's entity metadata from the package files without loading the map (the world package and its external
 *    entity packages, class chains resolved through UEntityClassMetaData, as UEntityWorldMetaData does);
 * 2. loads the map, initializes its world as an editor world, saves every loaded entity package of the map (the world package
 *    and its external entity packages, under their own names) to Saved/EntityMetaData/Verify/<Map>, and reads those files
 *    back the same way. This goes through SavePackage itself: PreSave, export harvesting, payload serialization and its
 *    reference checks. -KeepSaved keeps the saved files;
 * 3. compares both and logs every difference: entities on one side only, parent, package, class, flags, metadata counts
 *    and metadata fields, then the prefab chain of every entity that differs, to see where the difference comes from: the
 *    entity, its template in the prefab it belongs to, the template that one builds on in the parent prefab, and so on, both
 *    sides of each level (the prefab package read from its file, and the loaded prefab saved and read back). -DumpPrefabChains
 *    logs the chain of every entity, whether it differs or not; -PrefabChainFilter limits that to the entities whose path
 *    contains the text, and implies -DumpPrefabChains.
 *
 * Returns 0 when every map matches, 1 otherwise.
 *
 * UnrealEditor-Cmd <Project> -run=EntityMetaDataVerify -Maps=<Map>[+<Map>...] [-MapList=<File>]
 *     [-NoInitWorld] [-KeepSaved] [-DumpPrefabChains] [-PrefabChainFilter=<Text>] [-Tolerance=<Value>]
 *
 * The switches are applied to the properties below by UCommandlet::ApplyCommandLineSwitches.
 *
 * Maps are package files (.umap under a mounted content root), long package names (/Game/Maps/MyMap) or short names searched
 * on disk. A package that is not a map is verified as a prefab: its template tree, rooted at the class default object, the
 * same way. The map list file holds one map per line; empty lines and lines starting with # or ; are skipped.
 */
UCLASS()
class UEntityMetaDataVerifyCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UEntityMetaDataVerifyCommandlet();

	//~ Begin UCommandlet interface
	virtual int32 Main(const FString& Params) override;
	//~ End UCommandlet interface

private:
	/** -Maps=<Map>[+<Map>...]: the maps or prefabs to verify. */
	UPROPERTY()
	FString Maps;

	/** -MapList=<File>: a file listing more maps, one per line. */
	UPROPERTY()
	FString MapList;

	/** -NoInitWorld: load maps without initializing their world. */
	UPROPERTY()
	bool bNoInitWorld = false;

	/** -KeepSaved: keep the files the loaded maps were saved to. */
	UPROPERTY()
	bool bKeepSaved = false;

	/** -DumpPrefabChains: log the prefab chain of every entity, not only of the ones that differ. */
	UPROPERTY()
	bool bDumpPrefabChains = false;

	/** -PrefabChainFilter=<Text>: only log the prefab chains of entities whose path contains the text; implies -DumpPrefabChains. */
	UPROPERTY()
	FString PrefabChainFilter;

	/** -Tolerance=<Value>: absolute tolerance on floating point fields. */
	UPROPERTY()
	double Tolerance = UE_KINDA_SMALL_NUMBER;
};
