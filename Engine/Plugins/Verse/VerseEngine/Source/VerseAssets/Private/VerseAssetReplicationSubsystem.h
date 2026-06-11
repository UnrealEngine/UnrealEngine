// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Assets/AssetTypes.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"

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
