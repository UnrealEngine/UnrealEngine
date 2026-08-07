// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassEngineRenderISMProcessors.h"

#include "Mass/EntityFragments.h"
#include "MassEngineTypes.h"
#include "Mass/ExecutionContext.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassDestroyRenderStateContext.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Mesh/MassISMRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Mesh/MassStaticMeshRenderStateHelper.h"
#include "Misc/HashBuilder.h"
#include "StaticMeshComponentHelper.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineRenderISMProcessors)

namespace UE::MassEngine::Mesh
{
	// Returns true when this tombstone removed the group's last live instance, i.e. the caller must defer destruction of the ISM group entity.
	static bool DecrementLiveInstanceCount(FMassRenderISMFragment& ISMDescFragment)
	{
		if (!ensureMsgf(ISMDescFragment.NumLiveInstances > 0, TEXT("ISM group live-instance count underflow: tombstoning more slots than were ever live")))
		{
			return false;
		}
		--ISMDescFragment.NumLiveInstances;
		return ISMDescFragment.NumLiveInstances == 0;
	}

	// Tombstones the entity's slot and severs the entity-to-slot link; every removal site must go through here so the steps stay in lockstep.
	// Returns true when this removed the group's last live instance, i.e. the caller must defer destruction of the ISM group entity.
	static bool TombstoneInstance(FMassRenderISMFragment& ISMDescFragment, FMassRenderISMInstanceFragment& ISMInstanceFragment)
	{
		checkf(ISMDescFragment.PerInstanceSMData.IsValidIndex(ISMInstanceFragment.InstanceIndex), TEXT("The entity is out of sync with its instance"));
		ISMDescFragment.PerInstanceSMData[ISMInstanceFragment.InstanceIndex] = GetTombstoneMatrix();
#if WITH_EDITOR
		// A dead slot must not stay pickable: BuildInstanceData and UpdateInstances both pack a zero-color placeholder for nulled slots,
		// keeping editor data aligned with instance ordinals while denying picking a typed-element handle.
		if (ISMDescFragment.PerInstanceHitProxy.IsValidIndex(ISMInstanceFragment.HitProxyIndex))
		{
			ISMDescFragment.PerInstanceHitProxy[ISMInstanceFragment.HitProxyIndex] = nullptr;
		}
#endif // WITH_EDITOR
		ISMInstanceFragment.InstanceIndex = INDEX_NONE;
		return DecrementLiveInstanceCount(ISMDescFragment);
	}

	// Rebuilds a group's bounds from its live instances; the walk is proportional to the group size, so callers must coalesce.
	// Must run before the proxy is refreshed, since UpdateInstances publishes these bounds through BuildSceneDesc.
	// The rebuild-before-create half of that contract is discharged by UMassCreateRenderStateProcessor instead.
	static void RefreshGroupBounds(const FMassEntityView& GroupView)
	{
		const FMassRenderISMFragment& ISMDescFragment = GroupView.GetFragmentData<FMassRenderISMFragment>();
		const FTransformFragment& TransformFragment = GroupView.GetFragmentData<FTransformFragment>();
		FMassRenderPrimitiveFragment& RenderPrimitiveFragment = GroupView.GetFragmentData<FMassRenderPrimitiveFragment>();

		CalculateInstancedStaticMeshBounds(TransformFragment, ISMDescFragment, RenderPrimitiveFragment.LocalBounds, RenderPrimitiveFragment.WorldBounds);
	}
}

//----------------------------------------------------------------------//
// UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor
//----------------------------------------------------------------------//
void UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::ConfigureQueries(EntityManager);
	EntityQuery.AddRequirement<FMassTypeElementFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	EntityQuery.AddTagRequirement<FMassRenderISMCandidateTag>(EMassFragmentPresence::All);
	EntityQuery.AddConstSharedRequirement<FMassRenderISMLinkFragment>(EMassFragmentPresence::None);
	EntityQuery.AddRequirement<FMassRenderISMInstanceFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::None);
	EntityQuery.AddConstSharedRequirement<FMassISMGroupingFragment>(EMassFragmentPresence::Optional);

	ISMEntityComposition.Add<FTransformFragment>();
	ISMEntityComposition.Add<FMassVisualizationMeshFragment>();
	ISMEntityComposition.Add<FMassRenderStateFragment>();
	ISMEntityComposition.Add<FMassRenderPrimitiveFragment>();
	ISMEntityComposition.Add<FMassRenderISMFragment>();
	ISMEntityArchetype = EntityManager->CreateArchetype(ISMEntityComposition, FMassArchetypeCreationParams{"RenderISM"});
	ProcessorEntityCreationRequirements.AddCreatedArchetype(ISMEntityComposition);

	ISMEntityCompositionWithMaterialOverrides = ISMEntityComposition;
	ISMEntityCompositionWithMaterialOverrides.Add<FMassOverrideMaterialsFragment>();
	ISMEntityArchetypeWithMaterialOverrides = EntityManager->CreateArchetype(ISMEntityCompositionWithMaterialOverrides, FMassArchetypeCreationParams{"RenderISMwMaterialOverrides"});
	ProcessorEntityCreationRequirements.AddCreatedArchetype(ISMEntityCompositionWithMaterialOverrides);

#if WITH_EDITOR
	ISMEntityCompositionWithEditorMesh = ISMEntityComposition;
	ISMEntityCompositionWithEditorMesh.Add<FMassEditorVisualizationMeshFragment>();
	ISMEntityArchetypeWithEditorMesh = EntityManager->CreateArchetype(ISMEntityCompositionWithEditorMesh, FMassArchetypeCreationParams{"RenderISMwEditorMesh"});
	ProcessorEntityCreationRequirements.AddCreatedArchetype(ISMEntityCompositionWithEditorMesh);

	ISMEntityCompositionWithMaterialOverridesAndEditorMesh = ISMEntityCompositionWithMaterialOverrides;
	ISMEntityCompositionWithMaterialOverridesAndEditorMesh.Add<FMassEditorVisualizationMeshFragment>();
	ISMEntityArchetypeWithMaterialOverridesAndEditorMesh = EntityManager->CreateArchetype(ISMEntityCompositionWithMaterialOverridesAndEditorMesh, FMassArchetypeCreationParams{"RenderISMwMaterialOverridesAndEditorMesh"});
	ProcessorEntityCreationRequirements.AddCreatedArchetype(ISMEntityCompositionWithMaterialOverridesAndEditorMesh);
#endif // WITH_EDITOR

}

void UMassInstantiateStaticMeshAndCreateISMRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	struct FISMEntityInfo
	{
		uint32 SourceSharedFragmentHash = 0;
		const FMassStaticMeshFragment& StaticMeshFragment;
		const FMassVisualizationMeshFragment& MeshFragment;
		uint32 InstanceCount = 0;
		uint32 CurrentInstance = 0;
	};
	struct FISMEntityBatch
	{
		const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = nullptr;
		const FMassEditorVisualizationMeshFragment* EditorMeshFragment = nullptr;
		TArray<FISMEntityInfo> EntitiesInfo;
		TArray<FMassEntityHandle> CreatedEntities;
	};

	TArray<FISMEntityBatch> ISMEntityBatches;

	auto RetrieveISMEntityInfo = [&ISMEntityBatches](
		const FMassStaticMeshFragment& StaticMeshFragment,
		const FMassVisualizationMeshFragment& MeshFragment,
		const FMassOverrideMaterialsFragment* OverrideMaterialsFragment,
		const FMassEditorVisualizationMeshFragment* EditorMeshFragment,
		const FMassISMGroupingFragment* ISMGrouping,
		bool bCreateIfNotFound,
		FMassEntityHandle* ISMEntityHandle = nullptr) -> FISMEntityInfo*
	{
		FISMEntityBatch* Batch = ISMEntityBatches.FindByPredicate(
		[OverrideMaterialsFragment, EditorMeshFragment](const FISMEntityBatch& Batch)
			{
				return Batch.OverrideMaterialsFragment == OverrideMaterialsFragment &&
					Batch.EditorMeshFragment == EditorMeshFragment;
			});
		if (!Batch)
		{
			if (!bCreateIfNotFound)
			{
				return nullptr;
			}
			Batch = &ISMEntityBatches.Emplace_GetRef(OverrideMaterialsFragment, EditorMeshFragment);
		}

		// Build the source shared fragment hash.
		// Include ISM grouping ID when present so entities with different group scoping
		// (e.g., per-cell) get separate ISM entities even with the same mesh/vis flags.
		FHashBuilder SourceSharedFragmentsHash;
		SourceSharedFragmentsHash << &StaticMeshFragment << &MeshFragment;
		if (ISMGrouping)
		{
			SourceSharedFragmentsHash << ISMGrouping->GroupId;
		}

		// Find if the ISM entity already exist, if not add it
		FISMEntityInfo* ISMEntity;
		int32 Index = Batch->EntitiesInfo.IndexOfByPredicate([Hash = SourceSharedFragmentsHash.GetHash()](const FISMEntityInfo& ISMEntityInfo) { return ISMEntityInfo.SourceSharedFragmentHash == Hash; });
		if (Index == INDEX_NONE)
		{
			if (!bCreateIfNotFound)
			{
				return nullptr;
			}
			Index = Batch->EntitiesInfo.Num();
			ISMEntity = &Batch->EntitiesInfo.Emplace_GetRef(SourceSharedFragmentsHash.GetHash(), StaticMeshFragment, MeshFragment);
		}
		else
		{
			ISMEntity = &Batch->EntitiesInfo[Index];
		}

		if (ISMEntityHandle)
		{
			checkf(Index < Batch->CreatedEntities.Num(), TEXT("Expecting all the entities to be created at this point"));
			*ISMEntityHandle = Batch->CreatedEntities[Index];
		}
		return ISMEntity;
	};

	//////////////////////////////////////////////////////////////////////////////
	// First gather all the different ISM entities we need to create.
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&RetrieveISMEntityInfo](FMassExecutionContext& Context)
		{
			const FMassStaticMeshFragment& StaticMeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassVisualizationMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassVisualizationMeshFragment>();
			const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = Context.GetConstSharedFragmentPtr<FMassOverrideMaterialsFragment>();
#if WITH_EDITOR
			const FMassEditorVisualizationMeshFragment* EditorMeshFragment = Context.GetConstSharedFragmentPtr<FMassEditorVisualizationMeshFragment>();
#else
			const FMassEditorVisualizationMeshFragment* EditorMeshFragment = nullptr;
#endif // WITH_EDITOR

			// Find the batch matching the shared fragment
			const FMassISMGroupingFragment* ISMGrouping = Context.GetConstSharedFragmentPtr<FMassISMGroupingFragment>();
			FISMEntityInfo* ISMEntityInfo = RetrieveISMEntityInfo(StaticMeshFragment, MeshFragment, OverrideMaterialsFragment, EditorMeshFragment, ISMGrouping, /*bCreateIfNotFound*/true);
			checkf(ISMEntityInfo, TEXT("Expecting the ISM to be created"));
			ISMEntityInfo->InstanceCount += Context.GetNumEntities();
		});

	//////////////////////////////////////////////////////////////////////////////
	// Batch create the mass entities
	for (FISMEntityBatch& Batch : ISMEntityBatches)
	{
		FMassArchetypeHandle ArchetypeHandle;
		FMassArchetypeSharedFragmentValues SharedFragmentValues;
		if (!Batch.OverrideMaterialsFragment && !Batch.EditorMeshFragment)
		{
			ArchetypeHandle = ISMEntityArchetype;
		}
		else if (Batch.OverrideMaterialsFragment && !Batch.EditorMeshFragment)
		{
			SharedFragmentValues.Add(FConstSharedStruct::Make(*Batch.OverrideMaterialsFragment));
			ArchetypeHandle = ISMEntityArchetypeWithMaterialOverrides;
		}
#if WITH_EDITOR
		else if (!Batch.OverrideMaterialsFragment && Batch.EditorMeshFragment)
		{
			SharedFragmentValues.Add(FConstSharedStruct::Make(*Batch.EditorMeshFragment));
			ArchetypeHandle = ISMEntityArchetypeWithEditorMesh;
		}
		else if (Batch.OverrideMaterialsFragment && Batch.EditorMeshFragment)
		{
			SharedFragmentValues.Add(FConstSharedStruct::Make(*Batch.OverrideMaterialsFragment));
			SharedFragmentValues.Add(FConstSharedStruct::Make(*Batch.EditorMeshFragment));
			ArchetypeHandle = ISMEntityArchetypeWithMaterialOverridesAndEditorMesh;
		}
#endif // WITH_EDITOR

		for (const FISMEntityInfo& EntityInfo : Batch.EntitiesInfo)
		{
			FMassArchetypeSharedFragmentValues EntitySharedFragmentValues(SharedFragmentValues);
			EntitySharedFragmentValues.Add(FConstSharedStruct::Make(EntityInfo.MeshFragment));
			EntitySharedFragmentValues.Sort();
			Batch.CreatedEntities.Add(ExecutionContext.CreateEntity(ArchetypeHandle, EntitySharedFragmentValues));
		}
	}

	//////////////////////////////////////////////////////////////////////////////
	// Gather all the transforms for each ISM entity and linked them to the created ISM entity
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntityManager, &RetrieveISMEntityInfo](FMassExecutionContext& Context)
		{
			const FMassStaticMeshFragment& StaticMeshFragment = Context.GetConstSharedFragment<FMassStaticMeshFragment>();
			const FMassVisualizationMeshFragment& MeshFragment = Context.GetConstSharedFragment<FMassVisualizationMeshFragment>();
			const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = Context.GetConstSharedFragmentPtr<FMassOverrideMaterialsFragment>();
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TConstArrayView<FMassTypeElementFragment> TypeElementFragments = Context.GetFragmentView<FMassTypeElementFragment>();
#if WITH_EDITOR
			const FMassEditorVisualizationMeshFragment* EditorMeshFragment = Context.GetConstSharedFragmentPtr<FMassEditorVisualizationMeshFragment>();
#else
			const FMassEditorVisualizationMeshFragment* EditorMeshFragment = nullptr;
#endif // WITH_EDITOR

			FMassEntityHandle ISMEntityHandle;
			const FMassISMGroupingFragment* ISMGrouping = Context.GetConstSharedFragmentPtr<FMassISMGroupingFragment>();
			FISMEntityInfo* ISMEntityInfo = RetrieveISMEntityInfo(StaticMeshFragment, MeshFragment, OverrideMaterialsFragment, EditorMeshFragment, ISMGrouping, /*bCreateIfNotFound*/false, &ISMEntityHandle);
			checkf(ISMEntityInfo, TEXT("Expecting the ISM to be created"));
			FMassEntityView ISMEntityView(EntityManager, ISMEntityHandle);

			FMassRenderISMLinkFragment LinkedISMEntityFragmentValues;
			LinkedISMEntityFragmentValues.LinkedEntityHandle = ISMEntityHandle;
			const FConstSharedStruct LinkedISMEntityFragment = EntityManager.GetOrCreateConstSharedFragment(LinkedISMEntityFragmentValues);

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassRenderISMFragment& ISMDescFragment = ISMEntityView.GetFragmentData<FMassRenderISMFragment>();
				if (ISMDescFragment.PerInstanceSMData.Num() == 0)
				{
					ISMDescFragment.PerInstanceSMData.Reset();
					ISMDescFragment.PerInstanceSMData.Reserve(ISMEntityInfo->InstanceCount);
#if WITH_EDITOR
					ISMDescFragment.PerInstanceHitProxy.Reset();
					ISMDescFragment.PerInstanceHitProxy.Reserve(ISMEntityInfo->InstanceCount);
#endif // WITH_EDITOR
				}
				FMassRenderISMInstanceFragment ISMInfoFragment;
				ISMInfoFragment.InstanceIndex = ISMDescFragment.PerInstanceSMData.Add(TransformFragments[*EntityIt].GetTransform().ToMatrixWithScale());
				ISMDescFragment.NumLiveInstances++;
#if WITH_EDITOR
				ISMInfoFragment.HitProxyIndex = ISMDescFragment.PerInstanceHitProxy.Add(new HTypeElementHandleHitProxy(TypeElementFragments.Num() ? TypeElementFragments[*EntityIt].TypeElementHandle : FTypedElementHandle{}));
#endif // WITH_EDITOR

				const FMassEntityHandle EntityHandle = Context.GetEntity(*EntityIt);
				FMassArchetypeSharedFragmentValues SharedValues;
				SharedValues.Add(LinkedISMEntityFragment);
				Context.Defer().AddFragmentInstancesWithSharedFragments(EntityHandle, MoveTemp(SharedValues), MoveTemp(ISMInfoFragment));

				ISMEntityInfo->CurrentInstance++;
			}
		});

	//////////////////////////////////////////////////////////////////////////////
	// Finished the creation of the ISM entities
	for (const FISMEntityBatch& Batch : ISMEntityBatches)
	{
		for (int32 i = 0; i < Batch.EntitiesInfo.Num(); ++i)
		{
			const FISMEntityInfo& ISMInfo = Batch.EntitiesInfo[i];
			const FMassEntityHandle ISMEntityHandle = Batch.CreatedEntities[i];
			const FMassEntityView ISMEntityView(EntityManager, ISMEntityHandle);

			FTransformFragment& TransformFragment = ISMEntityView.GetFragmentData<FTransformFragment>();
			FMassRenderPrimitiveFragment& RenderPrimitiveFragment = ISMEntityView.GetFragmentData<FMassRenderPrimitiveFragment>();
			FMassRenderISMFragment& ISMDescFragment = ISMEntityView.GetFragmentData<FMassRenderISMFragment>();
			FMassRenderStateFragment& RenderStateFragment = ISMEntityView.GetFragmentData<FMassRenderStateFragment>();


			checkf(ISMDescFragment.InstancedStaticMeshSceneProxyDesc, TEXT("Expecting a valid proxy desc"));
			UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(ISMInfo.StaticMeshFragment, ISMInfo.MeshFragment, TransformFragment, *ISMDescFragment.InstancedStaticMeshSceneProxyDesc);
#if WITH_EDITOR
			if (Batch.EditorMeshFragment)
			{
				UE::MassEngine::Mesh::InitializePrimitiveSceneProxyDescFromEditorFragment(*Batch.EditorMeshFragment, *ISMDescFragment.InstancedStaticMeshSceneProxyDesc);
			}
#endif // WITH_EDITOR

			RenderPrimitiveFragment.bIsVisible = true;
			// Bounds are left to UMassCreateRenderStateProcessor, which computes them before building the proxy later in this same phase tick
			// (SetupRenderState, then CreateRenderState via ExecuteAfter). Nothing reads them in between.

			RenderStateFragment.CreateRenderStateHelper<FMassISMRenderStateHelper>(ISMEntityHandle, &EntityManager, RenderPrimitiveFragment, Batch.OverrideMaterialsFragment, ISMDescFragment);
		}
	}
}

//----------------------------------------------------------------------//
// UMassDirtyRenderISMInstanceProcessor
//----------------------------------------------------------------------//
UMassDirtyRenderISMInstanceProcessor::UMassDirtyRenderISMInstanceProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// SignalEntities destroys proxies and calls FScene::UpdatePrimitiveInstances, so it cannot run off the game thread.
	// The sibling render state processors all declare this; this one did not.
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::SetupRenderState;
}

void UMassDirtyRenderISMInstanceProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::InitializeInternal(Owner, EntityManager);

	if (const UWorld* World = GetWorld())
	{
		if (UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>())
		{
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::TransformChanged);
#if WITH_EDITOR
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::SelectionChanged);
#endif // WITH_EDITOR
		}
	}
}

void UMassDirtyRenderISMInstanceProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRenderISMInstanceFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddConstSharedRequirement<FMassRenderISMLinkFragment>();
	EntityQuery.AddLinkedEntityRequirement<FMassRenderISMFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddLinkedEntityRequirement<FMassRenderStateFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadWrite);
	// Declared for the bounds rebuild in the drain below. FMassEntityView bypasses requirement checking, so nothing would assert,
	// but the write only stays safe while these processors are kept off each other's threads.
	EntityQuery.AddLinkedEntityRequirement<FTransformFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddLinkedEntityRequirement<FMassRenderPrimitiveFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassDirtyRenderISMInstanceProcessor::SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext, FMassSignalNameLookup& EntitySignals)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	// One batching context for the whole pass: slow-path proxy destroys across all chunks collapse into a single BatchRemovePrimitives,
	// mirroring UMassDestroyRenderStateProcessor.
	FMassDestroyRenderStateContext BatchingContext(nullptr);

	// Groups whose recreate has already been scheduled by the slow path this pass; dedupes the deferred RemoveTag per group.
	TSet<FMassEntityHandle> SlowPathGroups;

	// Drained once after all chunks: a group's instances can span chunks, and both the bounds rebuild and UpdateInstances cover the whole group.
	// Handles rather than pointers, so the fragments are re-resolved after the query iteration that could invalidate them.
	TSet<FMassEntityHandle> GroupsToRefresh;

	TArray<FName> SignalsForEntity;
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntitySignals, &SignalsForEntity, &BatchingContext, &GroupsToRefresh, &SlowPathGroups](FMassExecutionContext& Context)
		{
			const TArrayView<FMassRenderISMInstanceFragment> ISMInfoFragments = Context.GetMutableFragmentView<FMassRenderISMInstanceFragment>();
			const FMassRenderISMLinkFragment LinkedISMEntityFragment = Context.GetConstSharedFragment<FMassRenderISMLinkFragment>();
			FMassRenderISMFragment* ISMDescFragment = Context.GetLinkedEntityFragmentPtr<FMassRenderISMFragment>();
			checkf(ISMDescFragment, TEXT("Expecting a ISM desc fragment"));
			FMassRenderStateFragment* RenderStateFragment = Context.GetLinkedEntityFragmentPtr<FMassRenderStateFragment>();
			checkf(RenderStateFragment, TEXT("Expecting a render state fragment"));
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();

			// Either kind of change - a moved slot or a tombstoned one - invalidates the group's cached bounds; a moved slot also needs pushing to the GPU.
			bool bGroupInstanceDataChanged = false;

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassRenderISMInstanceFragment& ISMInfo = ISMInfoFragments[*EntityIt];
				const int32 InstanceIndex = ISMInfo.InstanceIndex;

				if (InstanceIndex == INDEX_NONE)
				{
					// Already tombstoned by the destroy observer; its deferred RemoveElements has not flushed yet.
					// Same tolerance as the destroy observer itself - indexing or re-tombstoning here would corrupt the slot at [-1] and double-decrement the live count.
					continue;
				}

				checkf(ISMDescFragment->PerInstanceSMData.IsValidIndex(InstanceIndex), TEXT("The entity is out of sync with its instance"));
#if WITH_EDITOR
				const int32 HitProxyIndex = ISMInfoFragments[*EntityIt].HitProxyIndex;
				checkf(ISMDescFragment->PerInstanceHitProxy.IsValidIndex(HitProxyIndex), TEXT("The entity is out of sync with its instance type element"));
				checkf(ISMDescFragment->PerInstanceSMData.Num() == ISMDescFragment->PerInstanceHitProxy.Num(), TEXT("The ISM entity is out of sync"));
#endif // WITH_EDITOR

				SignalsForEntity.Reset();
				EntitySignals.GetSignalsForEntity(Context.GetEntity(*EntityIt), SignalsForEntity);

				const bool bTransformChanged = SignalsForEntity.Contains(UE::Mass::Signals::TransformChanged);
				if (SignalsForEntity.Num() == 1 && bTransformChanged)
				{
					// Fast path: just update the CPU-side slot.
					// The group is queued for one UpdateInstances after the signal pass (instances can span chunks), pushing the change to the GPU without tearing the SceneProxy down.
					ISMDescFragment->PerInstanceSMData[InstanceIndex] = TransformFragments[*EntityIt].GetTransform().ToMatrixWithScale();
					bGroupInstanceDataChanged = true;
				}
				else
				{
					// Slow path: the signal set is not a pure TransformChanged, so a full rebuild is required - the in-place update only refreshes transforms.
					// Never RemoveAt here: shifting the array invalidates every other instance's cached InstanceIndex and flickers entities that did not change.
					const bool bGroupHasNoLiveInstances = UE::MassEngine::Mesh::TombstoneInstance(*ISMDescFragment, ISMInfo);
					bGroupInstanceDataChanged = true;

					FMassPrimitiveRenderStateHelper& GroupHelper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
					if (!BatchingContext.IsInitialized())
					{
						BatchingContext.Initialize(GroupHelper.GetScene());
					}
					GroupHelper.DestroyRenderState(&BatchingContext);
					Context.Defer().RemoveElements<FMassRenderISMInstanceFragment, FMassRenderISMLinkFragment>(Context.GetEntity(*EntityIt));

					if (bGroupHasNoLiveInstances)
					{
						// Last live instance: destroy the group entity instead of scheduling a recreate that would rebuild a zombie proxy from an all-tombstone array.
						Context.Defer().DestroyEntity(LinkedISMEntityFragment.LinkedEntityHandle);
					}
					else
					{
						// Schedule the recreate once per group, not once per slow-path instance, and never for a group whose destroy is queued above.
						bool bAlreadyScheduled = false;
						SlowPathGroups.Add(LinkedISMEntityFragment.LinkedEntityHandle, &bAlreadyScheduled);
						if (!bAlreadyScheduled)
						{
							Context.Defer().RemoveTag<FMassSceneProxyCreatedTag>(LinkedISMEntityFragment.LinkedEntityHandle);
						}
					}
				}
			}

			if (bGroupInstanceDataChanged)
			{
				GroupsToRefresh.Add(LinkedISMEntityFragment.LinkedEntityHandle);
			}
		});

	if (BatchingContext.IsInitialized())
	{
		BatchingContext.Process();
	}

	// Only groups still carrying a live proxy: the bounds feed UpdateInstances through BuildSceneDesc, so they must be rebuilt on the line before it.
	// Groups the slow path tore down are skipped instead - UpdateInstances would no-op on the null proxy, and the bounds get overwritten by
	// UMassCreateRenderStateProcessor once the deferred tag removal flushes, which is the next phase tick rather than this one.
	// Emptied groups are skipped too, their deferred destroy taking the proxy with it.
	for (const FMassEntityHandle GroupHandle : GroupsToRefresh)
	{
		if (SlowPathGroups.Contains(GroupHandle))
		{
			continue;
		}

		const FMassEntityView GroupView(EntityManager, GroupHandle);
		if (GroupView.GetFragmentData<FMassRenderISMFragment>().NumLiveInstances > 0)
		{
			UE::MassEngine::Mesh::RefreshGroupBounds(GroupView);
			GroupView.GetFragmentData<FMassRenderStateFragment>().GetRenderStateHelper<FMassISMRenderStateHelper>().UpdateInstances();
		}
	}
}

// ----------------------------------------------------------------------//
// UMassISMDestroyRenderStateProcessor
//----------------------------------------------------------------------//
UMassISMDestroyRenderStateProcessor::UMassISMDestroyRenderStateProcessor()
{
	// The base class ctor already registered the transform/mesh/visualization types because its ConfigureQueries cannot express the real requirements (see the @Todo there),
	// so this observer also fires for non-ISM entities and relies on the INDEX_NONE skip in Execute to stay correct.
	ObservedTypes.Add(FMassRenderISMInstanceFragment::StaticStruct());
	ObservedTypes.Add(FMassRenderISMLinkFragment::StaticStruct());
	ObservedTypes.Add(FMassRenderISMCandidateTag::StaticStruct());
}

void UMassISMDestroyRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::ConfigureQueries(EntityManager);

	EntityQuery.AddRequirement<FMassRenderISMInstanceFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddConstSharedRequirement<FMassRenderISMLinkFragment>();
	EntityQuery.AddLinkedEntityRequirement<FMassRenderISMFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadWrite);
	// ReadWrite: Execute mutates the group's render state through the fragment's helper (DestroyRenderState), matching UMassDestroyRenderStateProcessor's declaration.
	EntityQuery.AddLinkedEntityRequirement<FMassRenderStateFragment, FMassRenderISMLinkFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassISMDestroyRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	// On the DestroyEntity path the observed entity's fragments cease to exist with it right after this observer runs,
	// so deferring their removal would only queue an extra archetype move per entity for nothing; it is only meaningful on the explicit fragment-removal path.
	const bool bEntityDestroyed = UE::MassEngine::Mesh::IsDestroyEntityPass(ExecutionContext);

	// The proxy destroy + recreation schedule targets the shared ISM group entity,
	// so issue it once per group rather than once per destroyed instance (a group's instances can span chunks).
	TSet<FMassEntityHandle> ProcessedGroups;

	// One batching context for the whole pass: proxy destroys across all affected groups collapse
	// into a single BatchRemovePrimitives, mirroring UMassDestroyRenderStateProcessor.
	FMassDestroyRenderStateContext BatchingContext(nullptr);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntityManager, bEntityDestroyed, &ProcessedGroups, &BatchingContext](FMassExecutionContext& Context)
		{
			const TArrayView<FMassRenderISMInstanceFragment> ISMInfoFragments = Context.GetMutableFragmentView<FMassRenderISMInstanceFragment>();
			const FMassRenderISMLinkFragment LinkedISMEntityFragment = Context.GetConstSharedFragment<FMassRenderISMLinkFragment>();

			// The group can already be gone: it destroys itself at zero live instances, and its collection may be processed first in a shared flush.
			// Every instance here is then necessarily tombstoned already, so there is nothing left to do.
			if (!EntityManager.IsEntityValid(LinkedISMEntityFragment.LinkedEntityHandle))
			{
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					ensureMsgf(ISMInfoFragments[*EntityIt].InstanceIndex == INDEX_NONE, TEXT("Instance with a live slot outlived its ISM group entity"));
				}
				return;
			}

			FMassRenderISMFragment* ISMDescFragment = Context.GetIndirectFragmentPtr<FMassRenderISMFragment>(LinkedISMEntityFragment.LinkedEntityHandle);
			checkf(ISMDescFragment, TEXT("Expecting a ISM desc fragment"));
			FMassRenderStateFragment* RenderStateFragment = Context.GetIndirectFragmentPtr<FMassRenderStateFragment>(LinkedISMEntityFragment.LinkedEntityHandle);
			checkf(RenderStateFragment, TEXT("Expecting a render state fragment"));

			bool bAnyInstanceTombstoned = false;
			bool bGroupHasNoLiveInstances = false;
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const int32 InstanceIndex = ISMInfoFragments[*EntityIt].InstanceIndex;

				// @Todo: Temps fix for a bug in Mass that prevents us from adding right requirements which would prevent multiple observer call
				// Check description of the problem here: UMassBaseStaticMeshDestroyRenderStateProcessor::ConfigureQueries
				if (InstanceIndex == INDEX_NONE)
				{
					continue;
				}
				bGroupHasNoLiveInstances |= UE::MassEngine::Mesh::TombstoneInstance(*ISMDescFragment, ISMInfoFragments[*EntityIt]);
				bAnyInstanceTombstoned = true;

				if (!bEntityDestroyed)
				{
					Context.Defer().RemoveElements<FMassRenderISMInstanceFragment, FMassRenderISMLinkFragment>(Context.GetEntity(*EntityIt));
				}
			}

			// Mirror the dirty-transform path: destroy the current proxy and schedule recreation so the tombstoned slots are reflected on the GPU.
			// Unlike the original RemoveAt approach, the instance count stays the same, which avoids the stale-index corruption that was causing the visible flicker.
			if (bAnyInstanceTombstoned)
			{
				if (bGroupHasNoLiveInstances)
				{
					// Last live instance gone: destroy the group entity rather than scheduling a recreate that would rebuild a zombie proxy from an all-tombstone array.
					// Marked processed so a later chunk, which can only carry already-dead instances of it, does not schedule one either.
					ProcessedGroups.Add(LinkedISMEntityFragment.LinkedEntityHandle);
					FMassPrimitiveRenderStateHelper& GroupHelper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
					if (!BatchingContext.IsInitialized())
					{
						BatchingContext.Initialize(GroupHelper.GetScene());
					}
					GroupHelper.DestroyRenderState(&BatchingContext);
					Context.Defer().DestroyEntity(LinkedISMEntityFragment.LinkedEntityHandle);
				}
				else
				{
					bool bAlreadyProcessed = false;
					ProcessedGroups.Add(LinkedISMEntityFragment.LinkedEntityHandle, &bAlreadyProcessed);
					if (!bAlreadyProcessed)
					{
						FMassPrimitiveRenderStateHelper& GroupHelper = RenderStateFragment->GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
						if (!BatchingContext.IsInitialized())
						{
							BatchingContext.Initialize(GroupHelper.GetScene());
						}
						GroupHelper.DestroyRenderState(&BatchingContext);
						Context.Defer().RemoveTag<FMassSceneProxyCreatedTag>(LinkedISMEntityFragment.LinkedEntityHandle);
					}
				}
			}
		});

	if (BatchingContext.IsInitialized())
	{
		BatchingContext.Process();
	}

	// Bounds are deliberately NOT rebuilt here. This observer fires once per removal batch, so rebuilding per invocation walks the whole group
	// over and over during a teardown; UMassCreateRenderStateProcessor does it once instead, when it rebuilds the proxy this pass tore down.
}
