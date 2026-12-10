// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/World.h"
#include "Mass/Processor.h"
#include "MassSimulationLOD.h"
#include "MassReplicationTypes.h"
#include "MassReplicationFragments.h"
#include "MassSpawnerTypes.h"
#include "MassReplicationSubsystem.h"
#include "MassReplicationProcessor.generated.h"


class UMassReplicationSubsystem;
class UMassReplicatorBase;
class AMassClientBubbleInfoBase;
class UWorld;

/** 
 *  Base processor that handles replication and only runs on the server. You should derive from this per entity type (that require different replication processing). It and its derived classes 
 *  query Mass entity fragments and set those values for replication when appropriate, using the MassClientBubbleHandler.
 */
UCLASS(MinimalAPI)
class UMassReplicationProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	MASSREPLICATION_API UMassReplicationProcessor();

protected:
	MASSREPLICATION_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	MASSREPLICATION_API virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	MASSREPLICATION_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	MASSREPLICATION_API void PrepareExecution(FMassEntityManager& EntityManager);

protected:

	UPROPERTY(Transient)
	TObjectPtr<UMassReplicationSubsystem> ReplicationSubsystem = nullptr;

	FMassEntityQuery SyncClientData;
	FMassEntityQuery CollectViewerInfoQuery;
	FMassEntityQuery CalculateLODQuery;
	FMassEntityQuery AdjustLODDistancesQuery;
	FMassEntityQuery EntityQuery;

	/** Per-replicator-class entity queries. Slots are assigned lazily in PrepareExecution as new
	 *  replicator classes are encountered. Each replicator's AddRequirements is invoked once on its
	 *  assigned slot, then the slot's query is used for per-shared-fragment iteration in Execute.
	 *
	 *  Direct C-style array (rather than TArray) so each query lives at a fixed offset inside the
	 *  processor object; Mass requires queries it tracks to be processor-owned members at known
	 *  offsets. MAX_REPLICATOR_QUERIES is sized to accommodate a reasonable number of replicator
	 *  subclasses per game; bump if you hit the limit. */
	static constexpr int32 MAX_REPLICATOR_QUERIES = 8;
	FMassEntityQuery PerReplicatorQueries[MAX_REPLICATOR_QUERIES];

	/** Replicator class to PerReplicatorQueries slot index, populated lazily. Slots persist for the
	 *  processor's lifetime. */
	TMap<TSubclassOf<UMassReplicatorBase>, int32> ReplicatorClassToQueryIndex;
	int32 NextReplicatorQueryIndex = 0;
};

/**
 * Removes replicated entities from every client bubble as they get destroyed. This has to happen while the entities
 * still exist: the replicators' removal callbacks run in the entities' chunk context, and once all entities of a given
 * replicator are gone no chunk would be left to run them from.
 */
UCLASS(MinimalAPI)
class UMassReplicationEntityDestructionObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	MASSREPLICATION_API UMassReplicationEntityDestructionObserver();

protected:
	MASSREPLICATION_API virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	MASSREPLICATION_API virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	/** Returns the PerReplicatorQueries slot for the given replicator class, assigning and configuring one if needed. INDEX_NONE if out of slots. */
	int32 GetOrCreateReplicatorQuerySlot(UMassReplicatorBase& Replicator);

	/** Base requirements shared by all replicators, copied into each PerReplicatorQueries slot. */
	FMassEntityQuery EntityQuery;

	/** Minimal requirements, matches every observed replicated entity regardless of what its replicator requires. */
	FMassEntityQuery ObservedEntitiesQuery;

	/** Same layout and reasoning as UMassReplicationProcessor::PerReplicatorQueries; the slot indices are independent of the processor's. */
	static constexpr int32 MAX_REPLICATOR_QUERIES = 8;
	FMassEntityQuery PerReplicatorQueries[MAX_REPLICATOR_QUERIES];

	TMap<TSubclassOf<UMassReplicatorBase>, int32> ReplicatorClassToQueryIndex;
	int32 NextReplicatorQueryIndex = 0;
};

struct FMassReplicationContext
{
	FMassReplicationContext(UWorld& InWorld, const UMassLODSubsystem& InLODSubsystem, UMassReplicationSubsystem& InReplicationSubsystem)
		: World(InWorld)
		, LODSubsystem(InLODSubsystem)
		, ReplicationSubsystem(InReplicationSubsystem)
	{}

	UWorld& World;
	const UMassLODSubsystem& LODSubsystem;
	UMassReplicationSubsystem& ReplicationSubsystem;
};

UCLASS(MinimalAPI, Abstract)
class UMassReplicatorBase : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Must override to add specific entity query requirements for replication
	 * Usually we add replication processor handler requirements
	 * Replicated entities must keep these requirements for as long as they live: entities that stop matching them are
	 * neither updated nor removed from the client bubbles, not even when destroyed.
	 */
	virtual void AddRequirements(FMassEntityQuery& EntityQuery) PURE_VIRTUAL(UMassReplicatorBase::ConfigureQueries, );

	/**
	 * Must override to process the client replication
	 * This methods should call CalculateClientReplication with the appropriate callback implementation
	 */
	virtual void ProcessClientReplication(FMassExecutionContext& Context, FMassReplicationContext& ReplicationContext) PURE_VIRTUAL(UMassReplicatorBase::ProcessClientReplication, );

protected:
	/**
	 *  Implemented as straight template callbacks as when profiled this was faster than TFunctionRef. Its probably easier to pass Lamdas in to these
	 *  but Functors can also be used as well as TFunctionRefs etc. Its also fairly straight forward to call member functions via some Lamda glue code
	 */
	template<typename AgentArrayItem, typename CacheViewsCallback, typename AddEntityCallback, typename ModifyEntityCallback, typename RemoveEntityCallback>
	static void CalculateClientReplication(FMassExecutionContext& Context, FMassReplicationContext& ReplicationContext, CacheViewsCallback&& CacheViews, AddEntityCallback&& AddEntity, ModifyEntityCallback&& ModifyEntity, RemoveEntityCallback&& RemoveEntity);
};

template<typename AgentArrayItem, typename CacheViewsCallback, typename AddEntityCallback, typename ModifyEntityCallback, typename RemoveEntityCallback>
void UMassReplicatorBase::CalculateClientReplication(FMassExecutionContext& Context, FMassReplicationContext& ReplicationContext, CacheViewsCallback&& CacheViews
	, AddEntityCallback&& AddEntity, ModifyEntityCallback&& ModifyEntity, RemoveEntityCallback&& RemoveEntity)
{
#if UE_REPLICATION_COMPILE_SERVER_CODE
	TConstArrayView<FMassNetworkIDFragment> NetworkIDList = Context.GetFragmentView<FMassNetworkIDFragment>();
	TArrayView<FMassReplicationLODFragment> ViewerLODList = Context.GetMutableFragmentView<FMassReplicationLODFragment>();
	TArrayView<FMassReplicatedAgentFragment> ReplicatedAgentList = Context.GetMutableFragmentView<FMassReplicatedAgentFragment>();
	TConstArrayView<FReplicationTemplateIDFragment> TemplateIDList = Context.GetFragmentView<FReplicationTemplateIDFragment>();
	FMassReplicationSharedFragment& RepSharedFragment = Context.GetMutableSharedFragment<FMassReplicationSharedFragment>();

	CacheViews(Context);

	const double Time = ReplicationContext.World.GetRealTimeSeconds();
	const FMassClientHandle& ClientHandle = RepSharedFragment.CurrentClientHandle;
	check(ClientHandle.IsValid());
	checkSlow(RepSharedFragment.BubbleInfos[ClientHandle.GetIndex()] != nullptr);
	
	for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
	{
		FMassReplicatedAgentFragment& AgentFragment = ReplicatedAgentList[EntityIt];
		FMassReplicatedAgentData& AgentData = AgentFragment.AgentData;

		const EMassLOD::Type LOD = ViewerLODList[EntityIt].LOD;
		if (LOD < EMassLOD::Off)
		{
			AgentData.LOD = LOD;

			//if the handle isn't valid we need to add the agent
			if (!AgentData.Handle.IsValid())
			{
				typename AgentArrayItem::FReplicatedAgentType ReplicatedAgent;

				const FMassNetworkIDFragment& NetIDFragment = NetworkIDList[EntityIt];
				const FReplicationTemplateIDFragment& TemplateIDFragment = TemplateIDList[EntityIt];

				ReplicatedAgent.SetNetID(NetIDFragment.NetID);
				ReplicatedAgent.SetTemplateID(TemplateIDFragment.ID);

				AgentData.Handle = AddEntity(Context, EntityIt, ReplicatedAgent, ClientHandle);

				AgentData.LastUpdateTime = Time;
			}
			else
			{
				ModifyEntity(Context, EntityIt, LOD, Time, AgentData.Handle, ClientHandle);
			}
		}
		else
		{
			// as this is a fresh handle, if its valid then we can use the unsafe remove function
			if (AgentData.Handle.IsValid())
			{
				if constexpr (std::is_invocable_v<RemoveEntityCallback, FMassExecutionContext&, FMassEntityHandle, FMassReplicatedAgentHandle, FMassClientHandle>)
				{
					RemoveEntity(Context, Context.GetEntity(EntityIt), AgentData.Handle, ClientHandle);
				}
				else
				{
					RemoveEntity(Context, AgentData.Handle, ClientHandle);
				}
				AgentData.Invalidate();
			}
		}
	}
#endif //UE_REPLICATION_COMPILE_SERVER_CODE
}
