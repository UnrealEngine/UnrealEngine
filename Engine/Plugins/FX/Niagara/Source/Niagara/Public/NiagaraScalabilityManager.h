// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraEffectType.h"
#include "NiagaraCommon.h"

#include "NiagaraScalabilityManager.generated.h"

class FNiagaraWorldManager;
class FNiagaraSystemInstance;
class INiagaraScalabilityStateProvider;
class UNiagaraSystem;
class FReferenceCollector;

struct FNiagaraScalabilityManagedEntry
{
	/** Never null while registered. FNiagaraSystemInstance::Cleanup ensures against being destroyed registered. */
	FNiagaraSystemInstance* Instance = nullptr;

	/** Never null while registered. Unregistered explicitly by the provider during its own teardown. */
	INiagaraScalabilityStateProvider* Provider = nullptr;

	/**
	 * Garbage collection mirror for hosts that are UObjects, added by AddReferencedObjects. Null for hosts that
	 * are not.
	 */
	TObjectPtr<UObject> ProviderUObject;

	/** Flag to indicate whether we should be using the ProviderUObject path */
	uint8 bProviderIsUObject : 1 = false;
};

/** Working data and cached scalability relevant state for UNiagaraSystems. */
struct FNiagaraScalabilitySystemData
{
	FNiagaraScalabilitySystemData()
	: InstanceCount(0)
	, CullProxyCount(0)
	, bNeedsSignificanceForActiveOrDirty(0)
	, bNeedsSignificanceForCulled(0)
	{}
	uint16 InstanceCount = 0;
	uint16 CullProxyCount = 0;
	
	/** True if we need significance data for active instances of this system. */
	uint16 bNeedsSignificanceForActiveOrDirty : 1;
	/** True if we need significance data for culled instances of this system. */
	uint16 bNeedsSignificanceForCulled : 1;
};

USTRUCT()
struct FNiagaraScalabilityManager
{
	GENERATED_USTRUCT_BODY()

	FNiagaraWorldManager* WorldMan = nullptr;

	UPROPERTY(transient)
	TObjectPtr<UNiagaraEffectType> EffectType;

	TArray<FNiagaraScalabilityManagedEntry> ManagedEntries;

	TArray<FNiagaraScalabilityState> State;

	TMap<UNiagaraSystem*, int32> SystemDataIndexMap;
	TArray<FNiagaraScalabilitySystemData> SystemData;

	double LastUpdateTime;

	bool bRefreshOwnerAllowsScalability = false;

	FNiagaraScalabilityManager(FNiagaraWorldManager* InOwner);
	FNiagaraScalabilityManager();
	~FNiagaraScalabilityManager();
	void Update(float DeltaSeconds, bool bNewOnly);

	/** ProviderUObject is the provider as a UObject where it is one, so the post GC sweep can still see it. */
	void Register(FNiagaraSystemInstance& Instance, INiagaraScalabilityStateProvider& Provider, UObject* ProviderUObject);
	void Unregister(FNiagaraSystemInstance& Instance);

	void AddReferencedObjects(FReferenceCollector& Collector);
	void PreGarbageCollectBeginDestroy();

	void OnRefreshOwnerAllowsScalability();

	int32 NumRegisteredEntries() const { return ManagedEntries.Num(); }
	bool OwnsInstance(const FNiagaraSystemInstance& Instance) const;

	void Dump();

#if WITH_PARTICLE_PERF_CSV_STATS
	void CSVProfilerUpdate(FCsvProfiler* CSVProfiler);
#endif

#if WITH_EDITOR
	void OnSystemPostChange(UNiagaraSystem* System);
#endif//WITH_EDITOR

	void InvalidateCachedSystemData();

private: 
	struct FEntryIterationContext
	{
		TArray<int32> SignificanceIndices;
		TBitArray<> EntryRequiresUpdate;

		int32 MaxUpdateCount = 0;
		float WorstGlobalBudgetUse = 0.0f;

		uint8 bNewOnly : 1 = false;
		uint8 bProcessAllEntries : 1 = false;
		uint8 bHasDirtyState : 1 = false;
		uint8 bRequiresGlobalSignificancePass : 1 = false;
	};

	void UnregisterAt(int32 IndexToRemove);
	bool HasPendingUpdates() const { return DefaultContext.EntryRequiresUpdate.Num() > 0; }

	void UpdateInternal(FEntryIterationContext& Context);
	bool EvaluateCullState(FEntryIterationContext& Context, int32 EntryIndex, int32& UpdateCounter);
	void ProcessSignificance(UNiagaraSignificanceHandler* SignificanceHandler, FEntryIterationContext& Context);
	bool ApplyScalabilityState(int32 EntryIndex, ENiagaraCullReaction CullReaction, bool bNewOnly);

	FNiagaraScalabilitySystemData& GetSystemData(int32 EntryIndex, bool bForceRefresh=false);

	FEntryIterationContext DefaultContext;

	bool bRefreshCachedSystemData;
};
