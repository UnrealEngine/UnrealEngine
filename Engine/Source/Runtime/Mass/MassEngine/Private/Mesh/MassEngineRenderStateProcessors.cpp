// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassEngineRenderStateProcessors.h"

#include "AI/MassEngineNavigationProcessors.h"
#include "Mass/EntityFragments.h"
#include "MassEngineTypes.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Mass/ExecutionContext.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassISMRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "Mesh/MassStaticMeshRenderStateHelper.h"
#include "RenderDeferredCleanup.h"
#include "RenderingThread.h"
#include "StaticMeshComponentHelper.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineSceneUtils.h"
#include "Misc/Optional.h"
#include "StaticMeshSceneProxyDesc.h"
#if WITH_EDITOR
#include "Editor.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineRenderStateProcessors)

namespace UE::MassEngine::Mesh
{
	// Keeps stolen render state helpers alive until BeginCleanup deletes them on the game thread, once the render thread has drained.
	// Chosen over a ticker hop because it survives engine shutdown; see the call site for what the fence does not cover.
	class FMassRenderStateHelperCleanup : public FDeferredCleanupInterface
	{
	public:
		explicit FMassRenderStateHelperCleanup(TArray<TSharedPtr<FMassRenderStateHelper>>&& InHelpers)
			: Helpers(MoveTemp(InHelpers))
		{
		}

	private:
		TArray<TSharedPtr<FMassRenderStateHelper>> Helpers;
	};
}

// ----------------------------------------------------------------------//
// UMassCreateRenderStateProcessor
//----------------------------------------------------------------------//
UMassCreateRenderStateProcessor::UMassCreateRenderStateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = true; // @todo revisit if the execution is required on game thread
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CreateRenderState;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
	// Runs after dirty consumption and PSO-precache invalidation so per-frame state is deterministic before creation.
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::UpdateRenderState);
}

#if WITH_EDITOR
void UMassCreateRenderStateProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::InitializeInternal(Owner, EntityManager);

	// Proxy creation notifies the editor object cache with a raw helper pointer, which is only safe outside the end-of-frame queue window
	// where it would be deferred onto a FIFO with no removal API (see FMassBaseStaticMeshRenderStateHelper::NotifyRenderStateChanged).
	// a name-registered phase resolves to MAX and passes; whether it runs inside the end-of-frame queue window is its driver's to guarantee
	ensureMsgf(GetResolvedProcessingPhase() != EMassProcessingPhase::FrameEnd,
		TEXT("%s must not run in the FrameEnd processing phase: render state creation would queue editor object-cache events that can outlive the entity they point at. Move it to a phase that precedes end-of-frame updates."),
		*GetClass()->GetName());
}
#endif // WITH_EDITOR

void UMassCreateRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRenderStateFragment>(EMassFragmentAccess::ReadWrite);
	// Present on ISM group entities only: lets Execute skip proxy creation for groups whose instances are all tombstoned, and rebuild their bounds.
	EntityQuery.AddRequirement<FMassRenderISMFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	// Every producer of FMassRenderStateFragment requires a transform, and FMassPrimitiveRenderStateHelper::GetTransform asserts on it.
	// Requiring it here keeps an entity whose transform was stripped ahead of its deferred render-fragment removal out of the pass.
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassRenderPrimitiveFragment>(EMassFragmentAccess::ReadWrite, EMassFragmentPresence::Optional);
	EntityQuery.AddTagRequirement<FMassSceneProxyCreatedTag>(EMassFragmentPresence::None);
}

void UMassCreateRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	FRegisterComponentContext BatchingContext(nullptr);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&BatchingContext](FMassExecutionContext& Context)
		{
			const TArrayView<FMassRenderStateFragment>& RenderStateFragments = Context.GetMutableFragmentView<FMassRenderStateFragment>();
			const TConstArrayView<FMassRenderISMFragment> ISMDescFragments = Context.GetFragmentView<FMassRenderISMFragment>();
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const TArrayView<FMassRenderPrimitiveFragment> RenderPrimitiveFragments = Context.GetMutableFragmentView<FMassRenderPrimitiveFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				// An ISM group with no live instances must not build a proxy - it would be a zombie rendering nothing.
				// Destroy it instead of skipping: the tombstone paths already queue this destroy themselves (the command dedupes),
				// but a group populated empty by an external producer has no pending destroy and would otherwise re-match this query forever.
				if (!ISMDescFragments.IsEmpty() && ISMDescFragments[*EntityIt].NumLiveInstances == 0)
				{
					Context.Defer().DestroyEntity(Context.GetEntity(*EntityIt));
					continue;
				}

				FMassPrimitiveRenderStateHelper& Helper = RenderStateFragments[*EntityIt].GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();

				// Delayed entities are never tagged, so this query keeps matching them
				// until the completion task resets state to None.
				// DestroyRenderState() below guards a force-completion path that could advance the job set without resetting state;
				// CreateRenderState requires state None on entry.
				if (Helper.IsRenderStateDelayed())
				{
					if (Helper.IsPSOPrecaching())
					{
						continue;
					}
					Helper.DestroyRenderState();
				}

				if (!Helper.IsRenderStateCreated() && Helper.ShouldCreateRenderState())
				{
					// Rebuilding here coalesces every instance move and removal since the last proxy into a single walk of the group.
					// This covers proxy creation only. UpdateInstances is owned by UMassDirtyRenderISMInstanceProcessor's drain, which refreshes on the line before it.
					// UpdateTransform is owned by nobody: it publishes LocalBounds and GetBounds() as they stand, and no caller refreshes first,
					// so a group whose root transform moves would republish stale bounds. Nothing writes a group's transform today; see UE-389924.
					if (!ISMDescFragments.IsEmpty())
					{
						checkf(ISMDescFragments.Num() == RenderPrimitiveFragments.Num(),
							TEXT("An ISM group must carry the primitive fragment the bounds rebuild writes"));

						UE::MassEngine::Mesh::CalculateInstancedStaticMeshBounds(TransformFragments[*EntityIt], ISMDescFragments[*EntityIt],
							RenderPrimitiveFragments[*EntityIt].LocalBounds, RenderPrimitiveFragments[*EntityIt].WorldBounds);
					}

					if (!BatchingContext.IsInitialized())
					{
						BatchingContext.Initialize(Helper.GetWorld());
					}

					// Must run before CreateRenderState, whose precache-strategy branch depends on this job set.
					// Both calls are no-ops on a retry or once precached.
					Helper.MarkPrecachePSOsRequired();
					Helper.PrecachePSOs();
					Helper.CreateRenderState(&BatchingContext);
				}
				else
				{
					Context.Defer().AddTag<FMassSceneProxyCreatedTag>(Context.GetEntity(*EntityIt));
				}
			}
		});

	if (BatchingContext.IsInitialized())
	{
		BatchingContext.Process();
#if WITH_EDITOR
		// Make sure any new created hit proxies are taken into account by the ProxyMap
		if (GEditor)
		{
			GEditor->RedrawLevelEditingViewports(/*bInvalidateProxies*/true);
		}
#endif // WITH_EDITOR
	}
}

// ----------------------------------------------------------------------//
// UMassRenderStateDirtyUpdateProcessor
//----------------------------------------------------------------------//
UMassRenderStateDirtyUpdateProcessor::UMassRenderStateDirtyUpdateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bRequiresGameThreadExecution = true; // @todo revisit if the execution is required on game thread
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::UpdateRenderState;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
}

void UMassRenderStateDirtyUpdateProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::InitializeInternal(Owner, EntityManager);

	if (const UWorld* World = GetWorld())
	{
		if (UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>())
		{
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::TransformChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::MeshVisualPropertyChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::MeshChanged);
#if WITH_EDITOR
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::SelectionChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::LevelEditingStateChanged);
#endif // WITH_EDITOR
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::RenderStateDirty);
		}
	}
}

void UMassRenderStateDirtyUpdateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRenderStateFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassRenderStateDirtyUpdateProcessor::SignalEntities(
	FMassEntityManager& EntityManager,
	FMassExecutionContext& ExecutionContext,
	FMassSignalNameLookup& EntitySignals)
{
	const UObject* EntityManagerOwner = ExecutionContext.GetEntityManagerChecked().GetOwner();
	check(EntityManagerOwner);

	TArray<FName> SignalsForEntity;
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntitySignals, &SignalsForEntity](FMassExecutionContext& Context)
		{
			const TArrayView<FMassRenderStateFragment>& RenderStateFragments = Context.GetMutableFragmentView<FMassRenderStateFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassPrimitiveRenderStateHelper& Helper = RenderStateFragments[*EntityIt].GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
				SignalsForEntity.Reset();
				EntitySignals.GetSignalsForEntity(Context.GetEntity(*EntityIt), SignalsForEntity);

				bool bHandled = false;
				if (SignalsForEntity.Num() == 1)
				{
					if (SignalsForEntity[0] == UE::Mass::Signals::TransformChanged)
					{
						Helper.UpdateTransform();
						bHandled = true;
					}
#if WITH_EDITOR
					else if (SignalsForEntity[0] == UE::Mass::Signals::SelectionChanged)
					{
						Helper.UpdateSelection();
						bHandled = true;
					}
					else if (SignalsForEntity[0] == UE::Mass::Signals::LevelEditingStateChanged)
					{
						Helper.UpdateLevelInstanceEditingState();
						bHandled = true;
					}
#endif // WITH_EDITOR
				}

				if (!bHandled)
				{
					// A full rebuild changes mesh, materials, or visual flags feeding the PSO collect, so precaching must re-arm here.
					Helper.InvalidatePSOPrecache();
					Helper.DestroyRenderState();
					Context.Defer().RemoveTag<FMassSceneProxyCreatedTag>(Context.GetEntity(*EntityIt));
				}
			}
		});
}

// ----------------------------------------------------------------------//
// UMassDestroyRenderStateProcessor
//----------------------------------------------------------------------//
UMassDestroyRenderStateProcessor::UMassDestroyRenderStateProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ObservedTypes.Add(FMassRenderStateFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	bRequiresGameThreadExecution = true; // @todo revisit if the execution is required on game thread
}

void UMassDestroyRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassRenderStateFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassDestroyRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	TOptional<FMassDestroyRenderStateContext> BatchingContext;
	if (FSceneInterface* Scene = UE::MassEngine::GetScene(EntityManager))
	{
		BatchingContext.Emplace(Scene);
	}

	// The scene keeps a raw pointer to each helper's PrimitiveSceneData until a later FScene::Update consumes the proxy removal, so the helpers must outlive it:
	// steal them here and hand them to the deferred-cleanup fence below, which deletes them on the game thread once the render thread has caught up.
	TArray<TSharedPtr<FMassRenderStateHelper>> HelpersPendingRelease;
	HelpersPendingRelease.Reserve(EntityQuery.GetNumMatchingEntities(MakeArrayView(&ExecutionContext.GetEntityCollection(), 1)));

	// On the DestroyEntity path the entity and its tags cease to exist right after this observer runs, so the FMassSceneProxyCreatedTag removal is pure waste;
	// it is only meaningful on the explicit fragment-removal path.
	const bool bEntityDestroyed = UE::MassEngine::Mesh::IsDestroyEntityPass(ExecutionContext);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&BatchingContext, &HelpersPendingRelease, bEntityDestroyed](FMassExecutionContext& Context)
		{
			const TArrayView<FMassRenderStateFragment>& RenderStateFragments = Context.GetMutableFragmentView<FMassRenderStateFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassPrimitiveRenderStateHelper& Helper = RenderStateFragments[*EntityIt].GetRenderStateHelper<FMassPrimitiveRenderStateHelper>();
				Helper.DestroyRenderState(BatchingContext.GetPtrOrNull());
				// A stolen helper outlives its entity, but its fragment getters resolve through the dead EntityHandle:
				// nothing on it may be called after this point; it is kept alive only so the scene's raw FPrimitiveSceneInfoData pointer stays valid until the deferred delete.
				HelpersPendingRelease.Add(RenderStateFragments[*EntityIt].ReleaseRenderStateHelper());
				if (!bEntityDestroyed)
				{
					Context.Defer().RemoveTag<FMassSceneProxyCreatedTag>(Context.GetEntity(*EntityIt));
				}
			}
		});

	if (BatchingContext.IsSet())
	{
		BatchingContext->Process();
	}

	if (!HelpersPendingRelease.IsEmpty())
	{
		// Narrows the dangling window rather than closing it: the FPrimitiveSceneInfo holding the raw pointer survives until the next FScene::Update,
		// which this fence does not run. Closing it means moving the payload out of the helper entirely, tracked separately.
		BeginCleanup(new UE::MassEngine::Mesh::FMassRenderStateHelperCleanup(MoveTemp(HelpersPendingRelease)));
	}
}
