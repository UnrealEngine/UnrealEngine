// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EntityMetaDataProvider.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class UPackage;

namespace UE::EntityMetaData
{
	class FEntityMetaDataStore;
	struct FPackageContents;

	struct FScanOptions
	{
		/**
		 * Treat class default object exports as entity roots even when their class cannot be classified header-only.
		 * Used for prefab packages, whose template tree hangs under the generated class's CDO.
		 */
		bool bRootAtClassDefaultObjects = false;

		/** Resolves class metadata ahead of the entities that use it; optional. */
		IEntityClassMetaDataProvider* ClassProvider = nullptr;

		/**
		 * Load the objects the metadata references (meshes, materials) while reading, so the pools hold valid pointers. Off by
		 * default: the read then loads nothing and unresolved references are listed in the store. Packages gathered from live
		 * objects hold live references regardless.
		 */
		bool bLoadReferencedObjects = false;
	};

	struct FScanResult
	{
		/** Parent class of the first class default object root, when bRootAtClassDefaultObjects found one. */
		FTopLevelAssetPath ParentClassPath;
		int32 NumPackagesRead = 0;
		/** Totals over the package files read (not the live gathers), for the scan's log line and benchmarks. */
		int32 NumExports = 0;
		int32 NumEntities = 0;
		int32 NumMetadataStructs = 0;
		int32 NumUnresolvedObjectPaths = 0;
	};

	/**
	 * The package when its objects are what its file holds: loaded, fully loaded, not modified since it was loaded or saved,
	 * not newly created, and loaded under its own name (an instanced package loads a file under another name). Null otherwise.
	 */
	UE_API const UPackage* FindCleanLoadedPackage(FName PackageName);

	/**
	 * Gathers the entities a package saves from its objects instead of its file: the same entities, classes, flags and
	 * metadata a read of the file gives when the package is clean (see FindCleanLoadedPackage), through the same
	 * UObject::GetPackageStructuredMetadata hooks SavePackage calls, and no metadata when saves write no structured metadata
	 * (save.PackageOffsetTableEnabled off). Only used for a package that was just saved, whose objects are
	 * what was written; everything else is read from disk. The classes met are resolved through Options.ClassProvider before
	 * any metadata struct is gathered. OutExternalEntityOwners receives the entities flagged RF_HasDynamicImports.
	 */
	UE_API void GatherLivePackageContents(const UPackage& Package, FName PackageName, const FScanOptions& Options, FPackageContents& OutContents,
		FScanResult* InOutResult = nullptr, TArray<FSoftObjectPath>* OutExternalEntityOwners = nullptr);

	/**
	 * A loaded package and the externally saved entity packages loaded under it, recursively: entities outered to an entity
	 * flagged RF_HasDynamicImports and saved in their own package, as the dynamic imports resolved them. The package comes first.
	 * The in-memory counterpart of the folder listing ScanPackageMetaData does.
	 */
	UE_API void CollectLoadedEntityPackages(UPackage& Package, TArray<UPackage*>& OutPackages);

	/**
	 * Reads the entities one package file saves, without loading the package (Options.bLoadReferencedObjects loads the objects
	 * the metadata references) and without following external entity packages:
	 * the entities among its exports (classified through loaded classes or the package's import type hierarchies) and the
	 * metadata they stored in the package structured metadata. The classes met are resolved through Options.ClassProvider before
	 * any metadata struct is read. OutExternalEntityOwners receives the entities flagged RF_HasDynamicImports, whose externally
	 * saved children live in other packages. Returns false when the package could not be read.
	 */
	UE_API bool ReadPackageContents(const FString& Filename, FName PackageName, const FScanOptions& Options, FPackageContents& OutContents,
		FScanResult* InOutResult = nullptr, TArray<FSoftObjectPath>* OutExternalEntityOwners = nullptr);

	/**
	 * Reads the entity metadata of a package and, for every entity flagged RF_HasDynamicImports, of the externally saved
	 * entity packages whose outer is that entity, recursively, applying each package to OutStore (reset first). Mirrors what
	 * entity::InjectDynamicImportsFor resolves through the Asset Registry, using only package headers: an owner's external
	 * children are found in the folder UE::EntityPackage::GetEntityPackageName stores them in (the owner's path below its
	 * top-level entity, under the package's folder), each opened once; redirectors and packages outered to another entity
	 * are skipped. Returns false when the package could not be read.
	 */
	UE_API bool ScanPackageMetaData(const FString& Filename, FName PackageName, const FScanOptions& Options, FEntityMetaDataStore& OutStore,
		FScanResult* OutResult = nullptr);

	/** ScanPackageMetaData for a loaded world's package. Returns false when the world has no file on disk. */
	UE_API bool ScanWorldPackageMetaData(const UPackage& WorldPackage, IEntityClassMetaDataProvider* ClassProvider, FEntityMetaDataStore& OutStore);

	/**
	 * Whether UEntityClassMetaData and UEntityWorldMetaData are created: SceneGraph.EntityMetaData.Enabled (off by default),
	 * never in commandlets. Read when the editor starts and when a world is loaded.
	 */
	UE_API bool IsEnabled();

	/** Logs the store's tree with each entity's class, package and metadata, at Display verbosity. */
	UE_API void LogStore(const FEntityMetaDataStore& Store, const FString& Title);
}

#undef UE_API
