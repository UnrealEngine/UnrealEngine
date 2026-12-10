// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/NetDriver.h"
#include "Engine/StaticMeshActor.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsSubsystem.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "Templates/Function.h"
#include "InstancedActorsInjectedTestTypes.generated.h"

class UInstancedStaticMeshComponent;

// Only created in the explicitly selected test world through external subsystem activation
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsInjectedTestSubsystem : public UInstancedActorsSubsystem
{
	GENERATED_BODY()

public:
	static TWeakObjectPtr<UWorld> CreationWorld;

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;

	int32 GetRegisteredManagerCount() const { return Managers.Num(); }
	int32 GetPendingRequestCount() const { return PendingSpawnIndices.Num(); }
};

// Test data subclass exposing lifecycle hooks and protected state for injected instance tests
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsInjectedTestData : public UInstancedActorsData
{
	GENERATED_BODY()

public:
	static TFunction<void(UInstancedActorsInjectedTestData&)> ConstructionCallback;

	int32 InitializeCount = 0;
	int32 SpawnCount = 0;
	int32 BatchHookCount = 0;
	int32 DespawnCount = 0;
	int32 DeinitializeCount = 0;
	int32 LODChangeCount = 0;
	bool bAddGuidFragment = false;

	TArray<FBox> BoundsAtBatchHook;
	TArray<int32> EntitySlotsAtBatchHook;

	TFunction<void()> InitializeCallback;
	TFunction<void()> SpawnCallback;
	TFunction<void()> BatchHookCallback;
	TFunction<void()> ApplyDeltaCallback;
	TFunction<void()> LODChangedCallback;

	bool HasCookedSetup() const { return bHasSetupLoadedInstances; }
	bool HasInitialized() const { return bHasEverInitialized; }
	bool IsTestDetached() const { return bDetachedFromReplication; }
	bool IsObservedExemplarAlive() const { return ObservedExemplar.IsValid() && !ObservedExemplar->IsActorBeingDestroyed(); }
	int32 GetVisualizationCount() const { return InstanceVisualizations.Num(); }
	void SetTestCollisionMapping(UInstancedStaticMeshComponent& Component, uint16 TouchCounter, int32 InstanceIndex);
	void ClearTestCollisionMapping(int32 NumVisualizationsToKeep = 0) { InstanceVisualizations.SetNum(NumVisualizationsToKeep, EAllowShrinking::No); }

protected:
	TWeakObjectPtr<const AActor> ObservedExemplar;

	virtual void PostInitProperties() override;
	virtual void ModifyEntityTemplate(FMassEntityTemplateData& ModifiedTemplate, const AActor& ExemplarActor) override;
	virtual void OnInitialize() override { ++InitializeCount; if (InitializeCallback) { InitializeCallback(); } }
	virtual void OnSpawnEntities() override { ++SpawnCount; if (SpawnCallback) { SpawnCallback(); } }
	virtual void OnInjectedInstanceBatchSpawned() override;
	virtual void OnDespawnEntities() override { ++DespawnCount; }
	virtual void OnDeinitialize() override { ++DeinitializeCount; }
	virtual void OnBulkLODChanged(EInstancedActorsBulkLOD NewBulkLOD) override { ++LODChangeCount; if (LODChangedCallback) { LODChangedCallback(); } }
	virtual void ApplyInstanceDelta(FMassEntityManager& EntityManager, const FInstancedActorsDelta& Delta, TArray<FInstancedActorsInstanceIndex>& OutEntitiesToRemove) override;
};

UCLASS(Abstract, Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsAbstractInjectedTestData : public UInstancedActorsInjectedTestData
{
	GENERATED_BODY()
};

// Test manager exposing protected injection and lifecycle hooks without production test entry points
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestManager : public AInstancedActorsManager
{
	GENERATED_BODY()

public:
	AInstancedActorsInjectedTestManager();

	using AActor::SetRole;
	using AInstancedActorsManager::CreateInjectedInstanceData;
	using AInstancedActorsManager::GetOrCreateInjectedInstanceData;
	using AInstancedActorsManager::TryInitializeInjectedInstanceData;
	using AInstancedActorsManager::TrySpawnPendingInjectedInstances;
	using AInstancedActorsManager::RequestSpawnPendingInjectedInstances;
	using AInstancedActorsManager::DespawnAllEntities;
	using AInstancedActorsManager::ConvertCollisionIndexToInstanceIndex;
	using AInstancedActorsManager::FindActor;
	using AInstancedActorsManager::FindOrCreateActor;
	using AInstancedActorsManager::GetRepresentedClass;
	using AInstancedActorsManager::OnPersistentDataRestored;

	int32 InitialPopulationCount = 0;
	int32 SaveRequests = 0;
	TFunction<void()> InitializationCallback;

	void SetDataClass(TSubclassOf<UInstancedActorsData> DataClass) { InstancedActorsDataClass = DataClass; }
	void SetCookedAllocationCursor(uint16 Cursor) { NextInstanceDataID = Cursor; }
	uint16 GetCookedAllocationCursor() const { return NextInstanceDataID; }
	void AddTestInstanceData(UInstancedActorsData& Data) { PerActorClassInstanceData.Add(&Data); }
	void PadTestSlots(int32 NumSlots) { PerActorClassInstanceData.SetNum(NumSlots); }
	void PadTestSlotsWithData(UInstancedActorsData& Data, int32 Count) { while (PerActorClassInstanceData.Num() < Count) { PerActorClassInstanceData.Add(&Data); } }
	void TrimTestSlots(int32 Count) { PerActorClassInstanceData.SetNum(Count); }

	int32 GetTestComponentSlot(UInstancedStaticMeshComponent& Component) const
	{
		const int32* Slot = ISMComponentToInstanceDataMap.Find(&Component);
		return Slot ? *Slot : INDEX_NONE;
	}
	int32 GetTestComponentCount() const { return ISMComponentToInstanceDataMap.Num(); }

	void SetTestCell(const FBox& Bounds, const FTransform& ManagerToCell = FTransform::Identity, const FGuid& GridGuid = FGuid(), FName InRuntimeGrid = NAME_None, TOptional<bool> bHasSavedRuntimeGrid = TOptional<bool>());
	UInstancedActorsData* SeedInjectedTransforms(TSubclassOf<AActor> SourceActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags,
		TConstArrayView<FTransform> LocalTransforms, FInstancedActorsInstanceIndex& OutFirstInstanceIndex);

protected:
	virtual void PostActorCreated() override;
	virtual bool ShouldAutomaticallyRegister() const override { return false; }
	virtual void RequestActorSave(AActor* Actor) override { ++SaveRequests; }
	virtual void OnInitializeModifyAndSpawnEntities() override;
};

// Registered only on the selected test world's entity manager
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsInjectedTestObserver : public UMassProcessor
{
	GENERATED_BODY()

public:
	UInstancedActorsInjectedTestObserver();
	TFunction<void(FMassExecutionContext&)> Observe;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	FMassEntityQuery EntityQuery;
};

USTRUCT()
struct FInstancedActorsInjectedBoundaryFragment : public FMassFragment
{
	GENERATED_BODY()
};

UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsInjectedBoundaryObserver : public UMassProcessor
{
	GENERATED_BODY()

public:
	UInstancedActorsInjectedBoundaryObserver();
	TFunction<void()> Observe;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;
	FMassEntityQuery EntityQuery;
};

UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestSourceActor : public AActor
{
	GENERATED_BODY()
};

UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestReplacementActor : public AActor
{
	GENERATED_BODY()
};

UCLASS(Abstract, Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestAbstractActor : public AActor
{
	GENERATED_BODY()
};

UCLASS(Deprecated, Hidden, HideDropdown, NotPlaceable, Transient)
class ADEPRECATED_InstancedActorsInjectedTestActor : public AActor
{
	GENERATED_BODY()
};

UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestMeshActor : public AStaticMeshActor
{
	GENERATED_BODY()

public:
	AInstancedActorsInjectedTestMeshActor();
};

// Distinct template class with the same engine cube mesh fixture
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestOtherMeshActor : public AInstancedActorsInjectedTestMeshActor
{
	GENERATED_BODY()
};

UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class AInstancedActorsInjectedTestProbeActor : public AActor
{
	GENERATED_BODY()
};

// Minimal net driver for FObjectReplicator tests without sockets or packet transport
UCLASS(Hidden, HideDropdown, NotPlaceable, Transient)
class UInstancedActorsInjectedTestNetDriver : public UNetDriver
{
	GENERATED_BODY()

public:
	virtual bool IsAvailable() const override { return true; }
	virtual bool InitConnect(FNetworkNotify* InNotify, const FURL& ConnectURL, FString& Error) override { return false; }
	virtual bool InitListen(FNetworkNotify* InNotify, FURL& ListenURL, bool bReuseAddressAndPort, FString& Error) override { return false; }
	virtual void LowLevelSend(TSharedPtr<const FInternetAddr> Address, void* Data, int32 CountBits, FOutPacketTraits& Traits) override {}
	virtual ISocketSubsystem* GetSocketSubsystem() override { return nullptr; }
	virtual bool IsNetResourceValid() override { return false; }
};
