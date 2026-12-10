// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Engine/TimerHandle.h"
#include "GameFramework/Info.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Subsystems/WorldSubsystem.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"

#include "VersePerPlayerDataReplicationSubsystem.generated.h"

namespace verse
{
	class material;
}

/** Broadcast by AVersePerPlayerDataReplication when it is handed to another player controller, or detached (nullptr) while its player is away from the session. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnVersePerPlayerDataOwningPlayerChanged, APlayerController* /*NewOwningPlayerController*/);

/**
 * Actor that replicates data for only the owning player
 */
UCLASS(NotPlaceable, MinimalAPI)
class AVersePerPlayerDataReplication : public AInfo
{
	GENERATED_BODY()

public:
	AVersePerPlayerDataReplication();

	template <class T = APlayerController>
	T* GetPlayerController() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerController>, "'T' template parameter to GetPlayerController must be derived from APlayerController");
		return Cast<T>(GetOwner());
	}

	template <class T = APlayerController>
	T* GetPlayerControllerChecked() const
	{
		static_assert(UE::CPointerConvertibleTo<T, APlayerController>, "'T' template parameter to GetPlayerControllerChecked must be derived from APlayerController");
		return CastChecked<T>(GetOwner());
	}

	UFUNCTION(Server, Reliable)
	void ServerPropertyInterfaceValueChangedBool(FPropertyInterfaceKey Key, const FName& FieldId, bool NewValue);
	UFUNCTION(Server, Reliable)
	void ServerPropertyInterfaceValueChangedInt(FPropertyInterfaceKey Key, const FName& FieldId, int64 NewValue);
	UFUNCTION(Server, Reliable)
	void ServerPropertyInterfaceValueChangedDouble(FPropertyInterfaceKey Key, const FName& FieldId, double NewValue);

	void RegisterPropertyInterface(FPropertyInterfaceKey Key, verse::parameterized_property_interface* PropertyInterface);
	void UnregisterPropertyInterface(FPropertyInterfaceKey Key);

	/**
	 * Schedules a sweep, verse.TimeBetweenPropertyInterfaceCleanUp from now unless one is already pending, of the property interface entries registered here.
	 * An entry is destroyed once two consecutive sweeps found it unreachable from every entry held by a direct reference, with nothing referencing it or
	 * pointing at it in between (see KeepPropertyInterfaceAlive), so an entry dropped and picked up again within that delay keeps its replication copy.
	 * Call it whenever a direct reference or a child edge goes away.
	 */
	void RequestPropertyInterfaceSweep();

	/**
	 * Restarts the delay of the entry registered under Key: call it when the entry gets a direct reference or a parent entry points at it.
	 * Without it, an entry the last sweep found unreachable could be destroyed by the next one while a parent that survives that sweep (itself waiting
	 * for the sweep) points at it, and that parent, referenced again, would keep pointing at the destroyed copy.
	 */
	void KeepPropertyInterfaceAlive(FPropertyInterfaceKey Key)
	{
		UnreachableAtLastSweep.Remove(Key);
	}

	/** True if Key is registered here for PropertyInterface. */
	bool IsPropertyInterfaceRegistered(FPropertyInterfaceKey Key, const verse::parameterized_property_interface* PropertyInterface) const
	{
		return Key.IsValid() && KeyParamMap.FindRef(Key).Get() == PropertyInterface;
	}

	void OnPreLevelRemovedFromWorld();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	VERSEASSETS_API void AddMaterialReplicationLink(TNonNullPtr<verse::material> Material);
	VERSEASSETS_API void RemoveMaterialReplicationLink(TNonNullPtr<verse::material> Material);

	FSimpleMulticastDelegate OnPerPlayerDataReplicationDestroyed;

	/** Fired after SetOwningPlayerController changes the owning player controller; components that cache the controller (e.g. the Verse player UI) re-point themselves here. */
	FOnVersePerPlayerDataOwningPlayerChanged OnOwningPlayerControllerChanged;

	/** Re-owns this actor to NewOwningPlayerController (nullptr detaches it) so the replicated per-player data follows a player who leaves and later rejoins the same session. */
	VERSEASSETS_API void SetOwningPlayerController(APlayerController* NewOwningPlayerController);

private:
	void OnNetUpdateFrequencyChanged(IConsoleVariable* Var);
	void OnMinNetUpdateFrequencyChanged(IConsoleVariable* Var);
	void OnNetPriorityChanged(IConsoleVariable* Var);

	virtual void Destroyed() override;

	/** Returns true if some entries were found unreachable for the first time, so that another sweep must follow. */
	bool SweepUnreachablePropertyInterfaces();
	void CancelPropertyInterfaceSweep();
	/** Adds to InOutReached every entry reachable from Pending through child pointers, Pending included. Entries already in InOutReached are not walked again. */
	void GatherPropertyInterfacesReachableFrom(TArray<FPropertyInterfaceKey>&& Pending, TSet<FPropertyInterfaceKey>& InOutReached) const;

	TMap<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>> KeyParamMap;
	TMap<TObjectKey<verse::material>, int32> ReplicatedMaterialRefs;

	FTSTicker::FDelegateHandle SweepPropertyInterfacesHandle;
	/** Entries the last sweep found unreachable; the next sweep destroys the ones that are still unreachable. */
	TSet<FPropertyInterfaceKey> UnreachableAtLastSweep;
};

UCLASS(MinimalAPI)
class UVersePerPlayerDataReplicationSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	VERSEASSETS_API static AVersePerPlayerDataReplication* GetOrCreateReplicationActorForPlayer(APlayerController* Player);
	VERSEASSETS_API static AVersePerPlayerDataReplication* GetReplicationActorForPlayer(APlayerController* Player);

private:
	//~USubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override;
	//~End of USubsystem interface

	void OnPreLevelRemovedFromWorld(ULevel* Level, UWorld* World);

	AVersePerPlayerDataReplication* GetOrCreateReplicationActorForPlayerInternal(APlayerController& Player);

	UFUNCTION()
	void OnPlayerDestroyed(AActor* Actor);

	TMap<TObjectKey<APlayerController>, TWeakObjectPtr<AVersePerPlayerDataReplication>> ReplicationActors;

	/** Game-mode hook: parks the leaving player's replication actor instead of letting it die with the controller. */
	void OnGameModeLogoutEvent(AGameModeBase* GameMode, AController* Exiting);

	/** Game-mode hook: hands a parked replication actor back to a returning player as soon as they log in, so their previous Verse UI replicates to the new client even if no Verse code asks for it again. */
	void OnGameModePostLoginEvent(AGameModeBase* GameMode, APlayerController* NewPlayer);

	/** Detaches Player's replication actor and keeps it, keyed by the player's unique net id, for the keep-alive window. */
	void ParkReplicationActor(APlayerController& Player);

	/** Re-owns the replication actor parked for Player's unique net id to Player; returns nullptr when nothing is parked for it. */
	AVersePerPlayerDataReplication* ReclaimParkedReplicationActor(APlayerController& Player);

	/** Destroys the replication actor parked for UniqueNetId when the keep-alive window elapsed without the player returning. */
	void ExpireParkedReplicationActor(FUniqueNetIdRepl UniqueNetId);

	/** A replication actor whose player left the session, kept for that player's possible return. */
	struct FParkedReplicationActor
	{
		/** The detached replication actor. */
		TWeakObjectPtr<AVersePerPlayerDataReplication> Actor;

		/** Timer that destroys the actor when the keep-alive window elapses. */
		FTimerHandle ExpiryTimerHandle;
	};

	/** Replication actors of players who left, keyed by unique net id. */
	TMap<FUniqueNetIdRepl, FParkedReplicationActor> ParkedReplicationActors;

	/** Handle of the FGameModeEvents logout binding. */
	FDelegateHandle OnGameModeLogoutEventHandle;

	/** Handle of the FGameModeEvents post-login binding. */
	FDelegateHandle OnGameModePostLoginEventHandle;
};
