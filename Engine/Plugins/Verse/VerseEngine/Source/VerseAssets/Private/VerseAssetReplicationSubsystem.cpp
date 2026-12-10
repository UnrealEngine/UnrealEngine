// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetReplicationSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "VerseAssetsModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseAssetReplicationSubsystem)

int32 CVar_VerseAssets_MaxReplicatedAssetsPerReplicationActor = 1000;
FAutoConsoleVariableRef CVarVerseAssetsMaxReplicatedAssetsPerReplicationActor(TEXT("Verse.Assets.MaxReplicatedAssetsPerReplicationActor"), CVar_VerseAssets_MaxReplicatedAssetsPerReplicationActor, TEXT(""));

int32 CVar_VerseAssets_ReplicatedAssetsLogEvery = 1000;
FAutoConsoleVariableRef CVarVerseAssetsReplicatedAssetsLogEvery(TEXT("Verse.Assets.ReplicatedAssetsLogEvery"), CVar_VerseAssets_ReplicatedAssetsLogEvery, TEXT(""));

UVerseAssetReplicationSubsystem* UVerseAssetReplicationSubsystem::Get(const UWorld* InWorld)
{
	return InWorld ? InWorld->GetSubsystem<UVerseAssetReplicationSubsystem>() : nullptr;
}

bool UVerseAssetReplicationSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!Super::ShouldCreateSubsystem(Outer))
	{
		return false;
	}

	if (UWorld* World = Outer->GetWorld())
	{
		return World->GetNetMode() == NM_DedicatedServer || World->IsNetMode(NM_ListenServer);
	}

	return false;
}

bool UVerseAssetReplicationSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UVerseAssetReplicationSubsystem::PostInitialize()
{
	Super::PostInitialize();

	FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &UVerseAssetReplicationSubsystem::OnPreLevelRemovedFromWorld);
}

void UVerseAssetReplicationSubsystem::Deinitialize()
{
	for (TWeakObjectPtr<AVerseAssetReplication>& ReplicationActor : ReplicationActors)
	{
		if (ReplicationActor.IsValid())
		{
			ReplicationActor->RemoveAllReplicatedAssets();
		}
	}

	for (auto It = GetOwningSubsystems().CreateIterator(); It; ++It)
	{
		if (It->Value == this)
		{
			It.RemoveCurrent();
		}
	}

	ReplicationActors.Reset();
	AssetToReplicationActorMap.Reset();
	ManagedAssets.Reset();
	FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);

	Super::Deinitialize();
}

void UVerseAssetReplicationSubsystem::OnPreLevelRemovedFromWorld(ULevel* Level, UWorld* World)
{
	if (Level && World && World == GetWorld())
	{
		for (auto AssetIt = ManagedAssets.CreateIterator(); AssetIt; ++AssetIt)
		{
			verse::asset* Asset = AssetIt->Get();
			if (Asset && (Asset->GetTypedOuter<ULevel>() == Level))
			{
				if (TWeakObjectPtr<AVerseAssetReplication>* ReplicationActorPtr = AssetToReplicationActorMap.Find(Asset))
				{
					if (ReplicationActorPtr->IsValid())
					{
						(*ReplicationActorPtr)->RemoveReplicatedAsset(Asset);
					}

					AssetToReplicationActorMap.Remove(Asset);
				}

				RemoveOwningSubsystemEntry(Asset);
				AssetIt.RemoveCurrent();
			}
		}
	}
}

void UVerseAssetReplicationSubsystem::AddReplicatedAsset(TNonNullPtr<verse::asset> Asset)
{
	ensure(ManagedAssets.IndexOfByPredicate([Asset](const TWeakObjectPtr<verse::asset>& A) { return A.Get() == Asset.Get(); }) == INDEX_NONE);
	ensure(!AssetToReplicationActorMap.Contains(Asset.Get()));

	ManagedAssets.Add(Asset.Get());
	GetOwningSubsystems().Add(Asset.Get(), this);

	AVerseAssetReplication* RepActor = GetOrCreateReplicationActor();
	if (ensure(RepActor))
	{
		RepActor->AddReplicatedAsset(Asset);
		AssetToReplicationActorMap.Add(Asset.Get(), RepActor);
	}

	int32 NumAssets = ManagedAssets.Num();
	if (NumAssets - LastLoggedAssetNum >= CVar_VerseAssets_ReplicatedAssetsLogEvery)
	{
		UE_LOGF(LogVerseAssets, Log, "NumReplicatedAssets: %d, NumReplicationActors: %d", NumAssets, ReplicationActors.Num());
		LastLoggedAssetNum = NumAssets;
	}
}

TMap<FObjectKey, TWeakObjectPtr<UVerseAssetReplicationSubsystem>>& UVerseAssetReplicationSubsystem::GetOwningSubsystems()
{
	static TMap<FObjectKey, TWeakObjectPtr<UVerseAssetReplicationSubsystem>> OwningSubsystems;
	return OwningSubsystems;
}

void UVerseAssetReplicationSubsystem::RemoveFromOwningSubsystem(TNonNullPtr<verse::asset> Asset)
{
	// Assets are only added on the game thread, so one destroyed elsewhere (e.g. during async loading) has no entry.
	if (!IsInGameThread())
	{
		return;
	}

	TMap<FObjectKey, TWeakObjectPtr<UVerseAssetReplicationSubsystem>>& OwningSubsystems = GetOwningSubsystems();
	TWeakObjectPtr<UVerseAssetReplicationSubsystem> Subsystem;
	if (OwningSubsystems.RemoveAndCopyValue(Asset.Get(), Subsystem) && Subsystem.IsValid())
	{
		Subsystem->RemoveReplicatedAsset(Asset);
	}
}

void UVerseAssetReplicationSubsystem::RemoveOwningSubsystemEntry(const verse::asset* Asset)
{
	TMap<FObjectKey, TWeakObjectPtr<UVerseAssetReplicationSubsystem>>& OwningSubsystems = GetOwningSubsystems();
	const TWeakObjectPtr<UVerseAssetReplicationSubsystem>* Owner = OwningSubsystems.Find(Asset);
	if (Owner && *Owner == this)
	{
		OwningSubsystems.Remove(Asset);
	}
}

void UVerseAssetReplicationSubsystem::RemoveReplicatedAsset(TNonNullPtr<verse::asset> Asset)
{
	RemoveOwningSubsystemEntry(Asset.Get());

	for (int32 Index = 0; Index < ManagedAssets.Num(); Index++)
	{
		if (ManagedAssets[Index].GetEvenIfUnreachable() == Asset.Get())
		{
			ManagedAssets.RemoveAtSwap(Index);

			if (TWeakObjectPtr<AVerseAssetReplication>* ReplicationActorPtr = AssetToReplicationActorMap.Find(Asset.Get()))
			{
				if (ReplicationActorPtr->IsValid())
				{
					(*ReplicationActorPtr)->RemoveReplicatedAsset(Asset);
				}

				AssetToReplicationActorMap.Remove(Asset.Get());
			}

			break;
		}
	}
}

bool UVerseAssetReplicationSubsystem::IsAssetReplicated(TNonNullPtr<const verse::asset> Asset) const
{
	return AssetToReplicationActorMap.Contains(Asset.Get());
}

AVerseAssetReplication* UVerseAssetReplicationSubsystem::GetOrCreateReplicationActor()
{
	AVerseAssetReplication* ReplicationActor = FindFirstReplicationActorWithSpace();

	if (!ReplicationActor)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient; // Make sure this actor is not part of the undo redo (default value is RF_Transactional)
#if WITH_EDITOR
		SpawnParameters.bHideFromSceneOutliner = true;
#endif // WITH_EDITOR

		ReplicationActor = GetWorldRef().SpawnActor<AVerseAssetReplication>(SpawnParameters);
		ReplicationActors.Add(ReplicationActor);
	}

	return ReplicationActor;
}

AVerseAssetReplication* UVerseAssetReplicationSubsystem::FindFirstReplicationActorWithSpace() const
{
	for (const TWeakObjectPtr<AVerseAssetReplication>& ReplicationActor : ReplicationActors)
	{
		if (ReplicationActor.IsValid() && ReplicationActor->GetReplicatedAssetCount() < CVar_VerseAssets_MaxReplicatedAssetsPerReplicationActor)
		{
			return ReplicationActor.Get();
		}
	}

	return nullptr;
}

AVerseAssetReplication::AVerseAssetReplication(const FObjectInitializer& ObjectInitializer)
{
	bReplicates = true;
	bReplicateUsingRegisteredSubObjectList = true;
	bNetLoadOnClient = false;
	bAlwaysRelevant = true;
}

void AVerseAssetReplication::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
	Super::PreReplication(ChangedPropertyTracker);

	for (auto AssetIt = ReplicatedAssets.CreateIterator(); AssetIt; ++AssetIt)
	{
		if (!AssetIt->IsValid())
		{
			if (verse::asset* AssetPtr = AssetIt->GetEvenIfUnreachable())
			{
				RemoveReplicatedSubObject(AssetPtr);
				AssetIt.RemoveCurrent();
			}
		}
	}
}

void AVerseAssetReplication::AddReplicatedAsset(TNonNullPtr<verse::asset> Asset)
{
	ensureMsgf(!ReplicatedAssets.Contains(Asset), TEXT("Verse asset (%s) being replicated multiple times"), *GetNameSafe(Asset.Get()));
	AddReplicatedSubObject(Asset);
	ReplicatedAssets.Add(Asset);
}

void AVerseAssetReplication::RemoveReplicatedAsset(TNonNullPtr<verse::asset> Asset)
{
	RemoveReplicatedSubObject(Asset);
	ReplicatedAssets.Remove(Asset);
}

void AVerseAssetReplication::RemoveAllReplicatedAssets()
{
	for (auto AssetIt = ReplicatedAssets.CreateIterator(); AssetIt; ++AssetIt)
	{
		if (AssetIt->IsValid())
		{
			RemoveReplicatedSubObject(AssetIt->Get());
		}
	}

	ReplicatedAssets.Empty();
}

int32 AVerseAssetReplication::GetReplicatedAssetCount() const
{
	return ReplicatedAssets.Num();
}
