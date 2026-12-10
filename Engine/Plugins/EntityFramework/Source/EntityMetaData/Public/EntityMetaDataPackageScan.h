// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EntityMetaDataProvider.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class UPackage;

namespace UE::EntityMetaData
{
	class FEntityMetaDataStore;
	struct FEntityMetaDataChanges;
	struct FEntityMetaDataId;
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
		 * default: the read then loads nothing and unresolved references are listed in the store.
		 */
		bool bLoadReferencedObjects = false;
	};

	struct FScanResult
	{
		/** Parent class of the first class default object root, when bRootAtClassDefaultObjects found one. */
		FTopLevelAssetPath ParentClassPath;

		/** Packages whose summary and linker tables were read: the root package and the external entity packages visited or listed. */
		int32 NumPackagesRead = 0;

		/**
		 * Whether the package ScanPackageMetaData was asked to scan was read (summary and linker tables).
		 *
		 * Only this flag says the scan succeeded: the packages in the root package's folder can be read while the root package is not (its own
		 * file locked or damaged).
		 */
		bool bRootPackageRead = false;

		/** The package ScanPackageMetaData was asked to scan, as opposed to the externally saved entity packages it visits too. */
		FName RootPackageName;

		/**
		 * Whether the root package was saved with entity metadata: the package holds the writer's marker of the version being read
		 * (FEntityMetaDataPackageMarker), which the writer adds to every package it writes a record in.
		 *
		 * Neither an offset table nor a section is enough on its own, because:
		 *   - the offset table can be written for other reasons (the new serialization stack writes one without any section);
		 *   - the section can hold payloads other writers of package structured metadata add, and no entity metadata.
		 */
		bool bRootPackageHasEntityMetaData = false;

		/** The root package's flags, from its summary (EPackageFlags). */
		uint32 RootPackageFlags = 0;

		/** Totals over the package files read, for the scan's log line and benchmarks. */
		int32 NumExports = 0;
		int32 NumEntities = 0;
		int32 NumMetadataStructs = 0;
		int32 NumUnresolvedObjectPaths = 0;
	};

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
	 *
	 * Every entity of a package saved without entity metadata (no marker), or whose structured metadata index cannot be read, is flagged
	 * EIssue::MetaDataUnreadable.
	 *
	 * Game thread only, as every read and compose of entity metadata.
	 */
	UE_API bool ReadPackageContents(const FString& Filename, FName PackageName, const FScanOptions& Options, FPackageContents& OutContents,
		FScanResult* InOutResult = nullptr, TArray<FSoftObjectPath>* OutExternalEntityOwners = nullptr);

	/**
	 * Reads the entity metadata of a package and, for every entity flagged RF_HasDynamicImports, of the externally saved
	 * entity packages whose outer is that entity, recursively, applying each package to OutStore (reset first). Mirrors what
	 * entity::InjectDynamicImportsFor resolves through the Asset Registry, using only package headers: an owner's external
	 * children are found in the folder UE::EntityPackage::GetEntityPackageName stores them in (the owner's path below its
	 * top-level entity, under the package's folder), each opened once; redirectors and packages outered to another entity
	 * are skipped.
	 *
	 * Returns false when the package itself could not be read (FScanResult::bRootPackageRead), whatever its folder held.
	 */
	UE_API bool ScanPackageMetaData(const FString& Filename, FName PackageName, const FScanOptions& Options, FEntityMetaDataStore& OutStore,
		FScanResult* OutResult = nullptr);

	/**
	 * The folder where the engine saves the packages of InOwner's owned entities, when InOwner saves each of them in its own package.
	 *
	 * The engine names an entity's package after the entity's current path (UE::EntityPackage::GetEntityPackageName): the root package's name,
	 * then the entity's path below its top-level entity, with '.' as '/'. A child's package is its owner's package name plus the child's name,
	 * so the owner's package name is also the folder of its children's packages. This function computes it from InStore, without the live entity.
	 * The top-level entity is InOwner's outermost ancestor in InStore; its owned entities are in the root package's own folder.
	 *
	 * Example: a map /Game/M whose top-level entity holds Truck_1; Truck_1 owns Wheel_1 and Cabin, and Cabin owns Seat:
	 *   - the top-level entity's owned entities are in /Game/M (Truck_1's package is /Game/M/Truck_1);
	 *   - Truck_1's are in /Game/M/Truck_1 (Wheel_1's package is /Game/M/Truck_1/Wheel_1, Cabin's is /Game/M/Truck_1/Cabin);
	 *   - Cabin's are in /Game/M/Truck_1/Cabin (Seat's package is /Game/M/Truck_1/Cabin/Seat).
	 *
	 * Empty when InOwner is not in InStore, or when InRootPackageName is none.
	 */
	UE_API FString GetOwnedEntityPackageFolder(const FEntityMetaDataStore& InStore, FEntityMetaDataId InOwner, FName InRootPackageName);

	/**
	 * Reads the external entity packages of InOwners (entities of InOutStore, already applied, that save their owned entities in their own packages)
	 * from each owner's folder (GetOwnedEntityPackageFolder), and applies the packages to InOutStore as ScanPackageMetaData applies them: a package
	 * only when the package is an external entity package of the store, then the packages of the owners the package holds, recursively. What
	 * changed is added to InOutChanges.
	 *
	 * Used for a save that makes entities save their owned entities in their own packages. The packages already on disk in the owners'
	 * folders count again (removal placeholders included), and the store then holds what a full read would.
	 *
	 * Example: an entity Truck_1 placed in a map M (package /Game/M) starts saving its children in their own packages, and the package
	 * /Game/M/Truck_1/Cab of Truck_1's child Cab is still on disk from before: Cab's package is read and applied (a full read of map M
	 * reads that package too).
	 */
	UE_API void UpdateStoreFromOwnedEntityPackages(FName InRootPackageName, TConstArrayView<FSoftObjectPath> InOwners, const FScanOptions& InOptions, FEntityMetaDataStore& InOutStore, FEntityMetaDataChanges* InOutChanges);

	/**
	 * The object a redirector left in a package file points to, read from the redirector's DestinationObject asset registry tag in the
	 * file's header.
	 *
	 * Loading follows the redirector when an import names an object that was renamed or moved (FLinkerLoad resolves a UObjectRedirector to its
	 * destination), so the metadata follows it too.
	 *
	 * False when the file holds no redirector of that name.
	 */
	UE_API bool ReadRedirectorDestination(const FString& InFilename, FName InObjectName, FSoftObjectPath& OutDestination);

	/** ScanPackageMetaData for a loaded world's package. Returns false when the world has no file on disk. */
	UE_API bool ScanWorldPackageMetaData(const UPackage& WorldPackage, IEntityClassMetaDataProvider* ClassProvider, FEntityMetaDataStore& OutStore);

	/**
	 * Whether UEntityClassMetaData and UEntityWorldMetaData are created: SceneGraph.EntityMetaData.Enabled (off by default),
	 * never in commandlets. Read when the editor starts and when a world is loaded. The console cannot change it (read only): it is set in an
	 * ini or on the command line. Only a test switches it from code, which creates or removes them at once (EntityMetaDataEnabledForTests.h).
	 */
	UE_API bool IsEnabled();

	/** Logs the store's tree with each entity's class, package and metadata, at Display verbosity. */
	UE_API void LogStore(const FEntityMetaDataStore& Store, const FString& Title);
}

#undef UE_API
