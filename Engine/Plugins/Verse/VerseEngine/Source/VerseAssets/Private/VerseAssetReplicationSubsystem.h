// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"

#include "VerseAssetReplicationSubsystem.generated.h"

namespace verse
{
	class asset;
}

UCLASS(MinimalAPI)
class UVerseAssetReplicationSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:

	VERSEASSETS_API static UVerseAssetReplicationSubsystem* Get(const UWorld* InWorld);

	VERSEASSETS_API void AddReplicatedAsset(TNonNullPtr<verse::asset> Asset);
	VERSEASSETS_API void RemoveReplicatedAsset(TNonNullPtr<verse::asset> Asset);

	/** Returns true if the given asset is currently marked for replication. */
	VERSEASSETS_API bool IsAssetReplicated(TNonNullPtr<const verse::asset> Asset) const;

	/** Removes the asset from the subsystem it was added to, if any. */
	VERSEASSETS_API static void RemoveFromOwningSubsystem(TNonNullPtr<verse::asset> Asset);

private:
	AVerseAssetReplication* GetOrCreateReplicationActor();
	AVerseAssetReplication* FindFirstReplicationActorWithSpace() const;

	//~USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	virtual void PostInitialize() override;
	virtual void Deinitialize() override;
	//~End of USubsystem interface

	void OnPreLevelRemovedFromWorld(ULevel* Level, UWorld* World);

	/** The subsystem each added asset belongs to, so assets don't each keep a pointer to theirs. Game thread only. */
	static TMap<FObjectKey, TWeakObjectPtr<UVerseAssetReplicationSubsystem>>& GetOwningSubsystems();
	void RemoveOwningSubsystemEntry(const verse::asset* Asset);

	TArray<TWeakObjectPtr<verse::asset>> ManagedAssets;
	TMap<FObjectKey, TWeakObjectPtr<AVerseAssetReplication>> AssetToReplicationActorMap;
	TArray<TWeakObjectPtr<AVerseAssetReplication>> ReplicationActors;

	int32 LastLoggedAssetNum = 0;
};

UCLASS()
class AVerseAssetReplication : public AActor
{
	GENERATED_BODY()

public:

	AVerseAssetReplication(const FObjectInitializer& ObjectInitializer);

	virtual void PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker) override;

	void AddReplicatedAsset(TNonNullPtr<verse::asset> Asset);
	void RemoveReplicatedAsset(TNonNullPtr<verse::asset> Asset);
	void RemoveAllReplicatedAssets();

	int32 GetReplicatedAssetCount() const;

private:

#if WITH_EDITOR
	virtual bool IsSelectable() const override { return false; }
#endif // WITH_EDITOR

	TSet<TWeakObjectPtr<verse::asset>> ReplicatedAssets;
};
