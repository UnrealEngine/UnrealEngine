// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "Containers/Set.h"
#include "GameFramework/Info.h"
#include "Subsystems/WorldSubsystem.h"
#include "PropertyInterface/VerseParameterizedPropertyInterface.h"

#include "VersePerPlayerDataReplicationSubsystem.generated.h"

namespace verse
{
	class material;
}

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
	 * True if the property interface entry registered under Key is reachable by walking the child graph down
	 * from an entry held by a direct reference. The reachable set is rebuilt at most once per frame.
	 */
	bool IsPropertyInterfaceEntryReachable(FPropertyInterfaceKey Key);

	void OnPreLevelRemovedFromWorld();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	VERSEASSETS_API void AddMaterialReplicationLink(TNonNullPtr<verse::material> Material);
	VERSEASSETS_API void RemoveMaterialReplicationLink(TNonNullPtr<verse::material> Material);

	FSimpleMulticastDelegate OnPerPlayerDataReplicationDestroyed;

private:
	void OnNetUpdateFrequencyChanged(IConsoleVariable* Var);
	void OnMinNetUpdateFrequencyChanged(IConsoleVariable* Var);
	void OnNetPriorityChanged(IConsoleVariable* Var);

	virtual void Destroyed() override;

	void RebuildReachablePropertyInterfaces();

	TMap<FPropertyInterfaceKey, TWeakObjectPtr<verse::parameterized_property_interface>> KeyParamMap;
	TMap<TObjectKey<verse::material>, int32> ReplicatedMaterialRefs;

	TSet<FPropertyInterfaceKey> ReachablePropertyInterfaces;
	/** Frame ReachablePropertyInterfaces was built on, offset by one so that zero always reads as stale. */
	uint64 ReachablePropertyInterfacesFrame = 0;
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
};
