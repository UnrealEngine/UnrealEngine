// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_EDITOR
#include "CoreMinimal.h"
#include "Misc/LazySingleton.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "UObject/ObjectMacros.h"
#include "WorldPartition/ActorDescList.h"
#include "ModuleDescriptor.h"

class UActorDescContainer;

class FWorldPartitionClassDescRegistry : public FActorDescList
{
	using FNameClassDescMap = TMap<FTopLevelAssetPath, TUniquePtr<FWorldPartitionActorDesc>*>;
	using FParentClassMap = TMap<FTopLevelAssetPath, FTopLevelAssetPath>;
	using FRedirectClassMap = TMap<FTopLevelAssetPath, FTopLevelAssetPath>;

public:
	static ENGINE_API FWorldPartitionClassDescRegistry& Get();
	static ENGINE_API void TearDown();

	ENGINE_API void Initialize();
	ENGINE_API void Uninitialize();
	
	ENGINE_API bool IsInitialized() const;

	ENGINE_API void PrefetchClassDescs(const TArray<FTopLevelAssetPath>& InClassPaths);

	ENGINE_API bool IsRegisteredClass(const FTopLevelAssetPath& InClassPath) const;

	ENGINE_API bool IsDerivedFrom(const FWorldPartitionActorDesc* InClassDesc, const FWorldPartitionActorDesc* InParentClassDesc) const;

	DECLARE_EVENT_OneParam(FWorldPartitionClassDescRegistry, FClassDescriptorUpdated, const FWorldPartitionActorDesc*);
	FClassDescriptorUpdated& OnClassDescriptorUpdated() { return ClassDescriptorUpdatedEvent; }

private:
	ENGINE_API void PrefetchClassDesc(UClass* InClass);

	ENGINE_API void RegisterClassDescriptor(FWorldPartitionActorDesc* InClassDesc);
	ENGINE_API void UnregisterClassDescriptor(FWorldPartitionActorDesc* InClassDesc);

	ENGINE_API void RegisterClassDescriptorFromAssetData(const FAssetData& InAssetData);
	ENGINE_API void RegisterClassDescriptorFromActorClass(const UClass* InActorClass);

	friend class FActorDescArchive;
	friend class UActorDescContainer;
	friend struct FWorldPartitionClassDescRegistryTestAccessor;

public:
	ENGINE_API const FWorldPartitionActorDesc* GetClassDescDefault(const FTopLevelAssetPath& InClassPath) const;
	ENGINE_API const FWorldPartitionActorDesc* GetClassDescDefaultForActor(const FTopLevelAssetPath& InClassPath) const;
	ENGINE_API const FWorldPartitionActorDesc* GetClassDescDefaultForClass(const FTopLevelAssetPath& InClassPath) const;

private:
	friend class UWorldPartitionResaveActorsBuilder;
	const FParentClassMap& GetParentClassMap() const { check(IsInitialized()); return ParentClassMap; }

	ENGINE_API void OnObjectPreSave(UObject* InObject, FObjectPreSaveContext InSaveContext);
	ENGINE_API void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InPropertyChangedEvent);

	ENGINE_API void OnGarbageCollectStarted();

	ENGINE_API void OnPluginLoadingPhaseComplete(ELoadingPhase::Type InLoadingPhase, bool bInPhaseSuccessful);

	ENGINE_API void OnAssetRemoved(const FAssetData& InAssetData);
	ENGINE_API void OnAssetRenamed(const FAssetData& InAssetData, const FString& InOldObjectPath);

	ENGINE_API void RegisterClass(UClass* Class);
	ENGINE_API void RegisterClasses();

	// Returns the updated descriptor if one was modified (for deferred broadcast outside the lock), or nullptr.
	ENGINE_API const FWorldPartitionActorDesc* UpdateClassDescriptor(UObject* InObject, bool bOnlyIfExists);

	// Replaces a registered descriptor, keeping the old one alive in RetiredClassDescs. Assumes ClassDescLock is held.
	ENGINE_API void ReplaceClassDescriptor(TUniquePtr<FWorldPartitionActorDesc>& InOutClassDesc, TUniquePtr<FWorldPartitionActorDesc>&& InNewClassDesc);

	ENGINE_API void ValidateInternalState();

	ENGINE_API FTopLevelAssetPath RedirectClassPath(const FTopLevelAssetPath& InClassPath) const;

	// Internal variants that assume ClassDescLock is already held by the caller
	const FWorldPartitionActorDesc* GetClassDescDefaultInternal(const FTopLevelAssetPath& InClassPath) const;
	FTopLevelAssetPath RedirectClassPathInternal(const FTopLevelAssetPath& InClassPath) const;
	void PrefetchClassDescsInternal(const TArray<FTopLevelAssetPath>& InClassPaths);

	// Protects ClassByPath, ParentClassMap, RedirectClassMap and RetiredClassDescs from concurrent access.
	// OnGarbageCollectStarted takes it on the game thread while GC holds the GC lock, so never wait for the GC lock or the game thread while holding it
	// on another thread.
	mutable FTransactionallySafeCriticalSection ClassDescLock;

	// Replaced class descriptors. Readers get a descriptor under ClassDescLock but use it after releasing the lock, for example save workers
	// delta-serializing against it, so a replaced descriptor is kept alive until the next garbage collection or Uninitialize instead of being freed.
	// Readers on another thread than the game thread must hold the GC lock, as save workers do, or block the game thread while using it.
	TArray<TUniquePtr<FWorldPartitionActorDesc>> RetiredClassDescs;

	FNameClassDescMap ClassByPath;
	FParentClassMap ParentClassMap;
	FRedirectClassMap RedirectClassMap;
	FClassDescriptorUpdated ClassDescriptorUpdatedEvent;
};
#endif
