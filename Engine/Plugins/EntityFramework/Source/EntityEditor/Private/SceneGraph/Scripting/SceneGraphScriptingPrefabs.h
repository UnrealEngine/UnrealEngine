// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/ARFilter.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "SceneGraph/SceneGraphEditorTypes.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"

struct FAssetData;
class IAssetRegistry;
class UBaseEntity;
class UEntityPrefab;
class UObject;

namespace verse
{
	class entity;
}

/** Prefab asset helpers: handle and package name checks, registry tags, the parent chain, the Verse metadata of the last save and its lint. */
namespace UE::SceneGraphScripting
{
	/** Asset registry filter for every entity prefab asset, unsaved in-memory ones included. */
	FARFilter MakePrefabFilter();

	/** True for a prefab's generated class path, "<Package>.<Prefab>_C", never for a native class path. Needs no load. */
	bool IsPrefabGeneratedClassPath(const FString& ClassPath);

	/**
	 * Reads the parent class off the asset registry tag UBlueprint writes, so nothing has to load. The path is empty
	 * when the tag is missing, and bOutDerivesFromPrefab tells a prefab's generated class from a native class.
	 */
	void ReadParentClassTag(const FAssetData& InAssetData, FString& OutParentClassPath, bool& bOutDerivesFromPrefab);

	/** Generated class path from the registry entry, no load. Inferred from the asset path (bOutInferred set) when the tag is missing. */
	void ReadGeneratedClassTag(const FAssetData& InAssetData, FString& OutClassPath, bool& bOutInferred);

	/** The access specifier of the object's package as text: Public, EpicInternal or Private. Empty for a null object. */
	FString GetAccessSpecifierString(const UObject* Object);

	/** The Verse path the prefab's class is reachable at, read from the asset registry. Empty without a registry entry. */
	FString GetVersePathString(const UEntityPrefab* InPrefab);

	/** Base prefabs of InPrefab, nearest first, stopping at the first native class. OutChainSet holds the same prefabs for membership tests. */
	void BuildParentChain(const UEntityPrefab* InPrefab, FSceneGraphPrefabParentChain& OutChain, TSet<const UEntityPrefab*>& OutChainSet);

	/** Fills the Verse metadata block of OutDescription from the prefab's asset registry entry, marking coverage when it cannot. */
	void ReadPrefabVerseData(const UEntityPrefab* InPrefab, const FAssetData& AssetData, FSceneGraphPrefabDescription& OutDescription);

	/** Appends access and exposure findings to OutDescription from its Verse metadata, package and returned entities. */
	void LintPrefabDescription(const UEntityPrefab* InPrefab, FSceneGraphPrefabDescription& OutDescription);

	/** True when no play or simulate session is running. Raises otherwise: compiling a prefab reinstances its live instances. */
	bool ValidateNoPlaySession();

	/** The prefab handle when non-null and not pending deletion. Null on rejection (raised). */
	UEntityPrefab* ResolvePrefabHandle(UEntityPrefab* Prefab);

	/** ResolvePrefabHandle, also requiring a generated class. Null on rejection (raised). */
	UEntityPrefab* ResolvePrefab(UEntityPrefab* Prefab);

	/** The handle as the root entity of a prefab instance placed in a level. Null on rejection (raised), a prefab template included. */
	verse::entity* ResolvePlacedPrefabInstance(UBaseEntity* BaseEntity);

	/** The class a new prefab derives from, the plain entity when none is given. Null on rejection (raised). */
	TSubclassOf<verse::entity> ResolvePrefabParentClass(TSubclassOf<UBaseEntity> ParentClass);

	/** True when the mount point, given without slashes, can hold assets. Read-only roots such as /Temp cannot. */
	bool IsWritableContentRoot(const FName MountRoot);

	/** The open level's writable mount point without slashes, or Game when there is none. */
	FString GetProjectContentRoot();

	/**
	 * The package name for a new prefab asset at FolderPath, relative to the project content root unless rooted, where nothing
	 * exists yet. Empty on rejection (raised).
	 */
	FString MakeNewPrefabPackageName(const FString& FolderPath, const FString& AssetName);

	/**
	 * Raises the error for a prefab SceneGraphUtil couldn't create: its own reason when it gave one (e.g. the name isn't a
	 * legal Verse identifier), otherwise a generic one.
	 */
	void RaisePrefabCreationError(const FString& AssetName, const FString& PackageName, const FText& Reason);

	/** Registry disk size and load state of one package. */
	FSceneGraphPackingPackage DescribePackingPackage(IAssetRegistry& Registry, FName PackageName);
}
