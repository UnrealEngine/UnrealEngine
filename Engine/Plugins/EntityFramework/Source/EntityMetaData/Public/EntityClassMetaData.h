// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorSubsystem.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataProvider.h"
#include "EntityMetaDataStore.h"
#include "Templates/UniquePtr.h"
#include "UObject/TopLevelAssetPath.h"

#include "EntityClassMetaData.generated.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData
{
	/** Metadata of one prefab (entity class), read from the prefab package without loading it. */
	struct FEntityClassMetaData
	{
		/** The generated class, e.g. /Game/Prefabs/MyPrefab.MyPrefab_C */
		FTopLevelAssetPath ClassPath;

		/** The parent prefab class, or the native or Verse class the prefab derives from (e.g. /EntityFramework/_Verse/VNI/Entity.entity). */
		FTopLevelAssetPath ParentClassPath;

		FName PackageName;

		/**
		 * The template tree: the class default object is the root, template entities are its descendants, metadata comes from
		 * the package structured metadata.
		 */
		FEntityMetaDataStore Templates;
	};
}

/**
 * Editor subsystem holding editor-side metadata about entity classes (prefabs), read from their packages on disk without
 * loading them. Lives for the lifetime of the editor and is shared by all editor worlds. Entries are read on first request
 * and dropped when their package is saved or deleted, together with the cached classes deriving from them. Only created
 * with SceneGraph.EntityMetaData.Enabled (see UE::EntityMetaData::IsEnabled).
 *
 * Reading order is part of the contract: a class's parent chain is read before the class's own template tree, and the
 * scan of a world or a prefab asks for each entity's class before reading that entity's metadata. Entity metadata can
 * therefore always be interpreted as overrides on top of fully present class metadata.
 */
UCLASS(MinimalAPI)
class UEntityClassMetaData : public UEditorSubsystem, public UE::EntityMetaData::IEntityClassMetaDataProvider
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnClassesInvalidated, TConstArrayView<FTopLevelAssetPath>);

	/** Returns the subsystem from GEditor, or nullptr when no editor is running or the metadata is disabled. */
	static UE_API UEntityClassMetaData* Get();

	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/**
	 * Metadata of a prefab class, read from its package on first request. Null for native and Verse classes, for classes
	 * whose package is not on disk, and for packages that turn out not to hold a class default object; negatives are cached too.
	 * The parent chain and the classes of nested prefab instances are read first, in that order.
	 */
	UE_API const UE::EntityMetaData::FEntityClassMetaData* FindOrLoad(const FTopLevelAssetPath& ClassPath);

	//~ Begin IEntityClassMetaDataProvider interface
	UE_API virtual void EnsureClassMetaData(const FTopLevelAssetPath& ClassPath) override;
	//~ End IEntityClassMetaDataProvider interface

	/** Already read metadata, or null. */
	UE_API const UE::EntityMetaData::FEntityClassMetaData* Find(const FTopLevelAssetPath& ClassPath) const;

	/** Visits every class read so far; classes known not to be prefab classes are skipped. */
	UE_API void ForEachCachedClass(TFunctionRef<void(const UE::EntityMetaData::FEntityClassMetaData& ClassMetaData)> Visitor) const;

	/**
	 * Drops every class read from the package, and every cached class deriving from one of them, so the next request rereads
	 * them. Broadcasts OnClassesInvalidated with the dropped classes.
	 */
	UE_API void InvalidatePackage(FName PackageName);

	/** Broadcast when cached classes are dropped: the metadata of their instances may no longer hold. */
	FOnClassesInvalidated& OnClassesInvalidated()
	{
		return ClassesInvalidatedEvent;
	}

	UE_API void Reset();

private:
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap);
	void OnPostReachabilityAnalysis();

	/** A null value is a cached negative: the class is known not to be a prefab class with a file on disk. */
	TMap<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>> Classes;
	/** Every package a cached class was read from, its external entity packages included, to the class. */
	TMultiMap<FName, FTopLevelAssetPath> ClassesByPackage;
	/** Parent class to the cached classes deriving directly from it. */
	TMultiMap<FTopLevelAssetPath, FTopLevelAssetPath> DerivedClasses;
	/** Packages of every cached class, negatives included: the ones whose save or delete invalidates something. */
	TSet<FName> CachedPackages;
	/** Classes whose package is being read; a request for one of them is a cycle and is ignored. */
	TSet<FTopLevelAssetPath> ClassesBeingRead;
	UE::EntityMetaData::FPackageWatcher PackageWatcher;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle PostReachabilityAnalysisHandle;
	FOnClassesInvalidated ClassesInvalidatedEvent;
};

#undef UE_API
