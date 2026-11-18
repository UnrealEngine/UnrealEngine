// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataStore.h"
#include "Subsystems/WorldSubsystem.h"

#include "EntityWorldMetaData.generated.h"

#define UE_API ENTITYMETADATA_API

/**
 * World subsystem holding editor-side metadata about the entities of an editor world, read from package headers on disk
 * without loading the entities (see UE::EntityMetaData::FEntityMetaDataStore). The store mirrors what is saved: it is
 * read when the world initializes, then each saved or deleted package of the world (the world package and the external
 * entity packages under its folder) is applied to it on the next tick, gathered from the saved objects themselves. Unsaved
 * edits are not tracked. Only created for EWorldType::Editor worlds, and only with SceneGraph.EntityMetaData.Enabled
 * (see UE::EntityMetaData::IsEnabled); never for PIE, game, or preview worlds.
 */
UCLASS(MinimalAPI)
class UEntityWorldMetaData : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStoreChanged, const UE::EntityMetaData::FEntityMetaDataStore&, const UE::EntityMetaData::FEntityMetaDataChanges&);

	/** Returns the subsystem for InWorld, or nullptr when InWorld is null, is not an editor world, or the metadata is disabled. */
	static UE_API UEntityWorldMetaData* Get(const UWorld* InWorld);

	//~ Begin UWorldSubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void PreDeinitialize() override;
	UE_API virtual void Deinitialize() override;
	//~ End UWorldSubsystem interface

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/** Rescans the world package (and its external entity packages) from disk, rebuilds the store. */
	UE_API void Refresh();

	/** Whether a package saves entities of this world: the world package, or a package under the folder named after it. */
	UE_API bool IsWorldEntityPackage(FName PackageName) const;

	/**
	 * Applies a saved package of the world to the store: gathered from the objects that were saved while
	 * the package is still clean and loaded, read from its file otherwise.
	 */
	UE_API void ApplySavedPackage(FName PackageName, const FString& Filename);

	/** Removes what a deleted package of the world saved from the store. */
	UE_API void RemoveDeletedPackage(FName PackageName);

	/** Applies the packages saved or deleted since the last tick now instead of waiting for the tick. */
	UE_API void FlushPendingPackages();

	const UE::EntityMetaData::FEntityMetaDataStore& GetStore() const
	{
		return Store;
	}

	/** Broadcast after saved or deleted packages or replaced objects were applied to the store; not on Refresh. */
	FOnStoreChanged& OnStoreChanged()
	{
		return StoreChangedEvent;
	}

	/** Broadcast by the store before it applies a change, while the records still hold their old values. Refresh resets the store without announcing it. */
	UE::EntityMetaData::FEntityMetaDataStore::FOnChanging& OnStoreChanging()
	{
		return Store.OnChanging();
	}

private:
	friend class FEntityMetaDataModule;

	/** Bound to FEditorDelegates::OnPreLoadWorldPackage: with entity metadata enabled, tags the load to leave the world's external entities unloaded. */
	static void OnPreLoadWorldPackage(FName PackageName, TSet<FName>& LoadTags);

	void OnPackagesChanged(TConstArrayView<UE::EntityMetaData::FPackageChange> Changes);
	void ApplyChanges(const UE::EntityMetaData::FEntityMetaDataChanges& Changes);

	void OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap);
	void OnPostReachabilityAnalysis();
	void OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths);

	UE::EntityMetaData::FEntityMetaDataStore Store;
	UE::EntityMetaData::FPackageWatcher PackageWatcher;
	FOnStoreChanged StoreChangedEvent;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle PostReachabilityAnalysisHandle;
	FDelegateHandle ClassesInvalidatedHandle;
};

#undef UE_API
