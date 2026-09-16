// Copyright Epic Games, Inc. All Rights Reserved.

#include "Light/MassEngineRenderLightProcessors.h"

#include "Engine/World.h"
#include "Light/MassAddLightContext.h"
#include "Light/MassEngineLightFragments.h"
#include "Light/MassEngineLightUtils.h"
#include "Light/MassLightRenderStateFragment.h"
#include "Light/MassLightRenderStateHelper.h"
#include "LightSceneDesc.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityFragments.h"
#include "Mass/ExecutionContext.h"
#include "MassDestroyRenderStateContext.h"
#include "MassEngineSceneUtils.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Misc/App.h"
#include "Misc/Optional.h"
#include "SceneInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineRenderLightProcessors)

namespace UE::MassEngine::Light::Private
{
	// Creates the helper matching LightType on the fragment, or returns null for a light type nothing can present.
	FMassLocalLightRenderStateHelper* CreateHelperForLightType(const EMassLightType LightType, FMassLightRenderStateFragment& OutRenderStateFragment)
	{
		switch (LightType)
		{
		case EMassLightType::Point:
			return OutRenderStateFragment.CreateRenderStateHelper<FMassPointLightRenderStateHelper>();
		case EMassLightType::Spot:
			return OutRenderStateFragment.CreateRenderStateHelper<FMassSpotLightRenderStateHelper>();
		case EMassLightType::Rect:
			return OutRenderStateFragment.CreateRenderStateHelper<FMassRectLightRenderStateHelper>();
		default:
			return nullptr;
		}
	}

	// Recomputes the desc and the create gate from the fragments, folding in whether this process renders at all.
	// Returns the new gate.
	bool RefreshRenderState(FMassLocalLightRenderStateHelper& Helper, FMassLightRenderStateFragment& RenderStateFragment, const FMassLightFragment& LightFragment
		, const FMassLightRadianceFragment& RadianceFragment, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment)
	{
		const bool bFragmentsRender = Helper.RefreshFromFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment);
		RenderStateFragment.bShouldCreateRenderState = bFragmentsRender && FApp::CanEverRender();
		return RenderStateFragment.bShouldCreateRenderState;
	}

	// Whether the fragment still names the light type the helper was built for; false also for a type nothing can present.
	bool LightTypeMatchesHelper(const FMassLightFragment& LightFragment, const FMassLocalLightRenderStateHelper& Helper)
	{
		ELightComponentType LightComponentType = LightType_Point;
		return UE::MassEngine::Light::TryGetLightComponentType(LightFragment.LightType, LightComponentType) && LightComponentType == Helper.GetLightType();
	}

	// Releases the live proxy through the batch, or asserts there is none in a world without a scene.
	void ReleaseSceneProxy(FMassLightRenderStateFragment& RenderStateFragment, FMassDestroyRenderStateContext* DestroyContext)
	{
		if (DestroyContext)
		{
			RenderStateFragment.ReleaseSceneProxy(*DestroyContext);
		}
		checkf(!RenderStateFragment.SceneProxy, TEXT("A light cannot hold a proxy in a world without a scene"));
	}

	// Drops the render state so the setup pass rebuilds it for the new light type, or parks a type it cannot present.
	// UMassLightDestroyProxyProcessor clears the created tag when the fragment goes.
	void DropRenderState(FMassExecutionContext& Context, const FMassEntityHandle Entity, FMassLightRenderStateFragment& RenderStateFragment
		, FMassDestroyRenderStateContext* DestroyContext)
	{
		ReleaseSceneProxy(RenderStateFragment, DestroyContext);
		Context.Defer().PushCommand<FMassCommandRemoveFragments<FMassLightRenderStateFragment>>(Entity);
	}

	// Drops the live proxy and clears the created tag so the next create pass rebuilds from the refreshed desc.
	void ScheduleRebuild(FMassExecutionContext& Context, const FMassEntityHandle Entity, FMassLightRenderStateFragment& RenderStateFragment
		, FMassDestroyRenderStateContext* DestroyContext)
	{
		ReleaseSceneProxy(RenderStateFragment, DestroyContext);
		Context.Defer().RemoveTag<FMassLightSceneProxyCreatedTag>(Entity);
	}
}

//----------------------------------------------------------------------//
// UMassLightSetupRenderStateProcessor
//----------------------------------------------------------------------//
UMassLightSetupRenderStateProcessor::UMassLightSetupRenderStateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	// GetDefault<TComponent>() seeds each new helper, and class default objects are game-thread state.
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::SetupRenderState;
}

void UMassLightSetupRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassLightFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassLightRadianceFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassLightInfluenceFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddConstSharedRequirement<FMassLightAssetsFragment>(EMassFragmentPresence::Optional);
	EntityQuery.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::None);
	EntityQuery.AddTagRequirement<FMassLightUnsupportedTag>(EMassFragmentPresence::None);
}

void UMassLightSetupRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			const TConstArrayView<FMassLightFragment> LightFragments = Context.GetFragmentView<FMassLightFragment>();
			const TConstArrayView<FMassLightRadianceFragment> RadianceFragments = Context.GetFragmentView<FMassLightRadianceFragment>();
			const TConstArrayView<FMassLightInfluenceFragment> InfluenceFragments = Context.GetFragmentView<FMassLightInfluenceFragment>();
			const FMassLightAssetsFragment* AssetsFragment = Context.GetConstSharedFragmentPtr<FMassLightAssetsFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(*EntityIt);
				const FMassLightFragment& LightFragment = LightFragments[*EntityIt];

				FMassLightRenderStateFragment RenderStateFragment;
				FMassLocalLightRenderStateHelper* Helper = UE::MassEngine::Light::Private::CreateHelperForLightType(LightFragment.LightType, RenderStateFragment);
				if (!Helper)
				{
					// Survives Test and Shipping, unlike an assert, and the tag keeps the entity out of this query so it logs once.
					UE_LOGF(LogMassEngine, Error, "Unhandled EMassLightType %d on entity %d; the entity never becomes a light"
						, static_cast<int32>(LightFragment.LightType), Entity.Index);
					Context.Defer().AddTag<FMassLightUnsupportedTag>(Entity);
					continue;
				}

				RenderStateFragment.LightComponentId = FLightComponentId::GetNextId();
				UE::MassEngine::Light::Private::RefreshRenderState(*Helper, RenderStateFragment, LightFragment, RadianceFragments[*EntityIt], InfluenceFragments[*EntityIt]
					, AssetsFragment);
				Context.Defer().PushCommand<FMassCommandAddFragmentInstances>(Entity, MoveTemp(RenderStateFragment));
			}
		});
}

//----------------------------------------------------------------------//
// UMassCreateLightRenderStateProcessor
//----------------------------------------------------------------------//
UMassCreateLightRenderStateProcessor::UMassCreateLightRenderStateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, EntityQuery(*this)
{
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::CreateRenderState;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
	// Matches the mesh path: dirty consumption runs first,
	// and the rebuild lands on the next frame's create pass once the deferred tag removal has flushed.
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::UpdateRenderState);
}

void UMassCreateLightRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddTagRequirement<FMassLightSceneProxyCreatedTag>(EMassFragmentPresence::None);
}

void UMassCreateLightRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	// One scene per entity manager, the same one the destroy passes remove from.
	// Without a scene the pass still runs, so the lights leave the query tagged and are not re-examined every frame.
	TOptional<FMassAddLightContext> BatchingContext;
	if (FSceneInterface* Scene = UE::MassEngine::GetScene(EntityManager))
	{
		BatchingContext.Emplace(Scene);
	}

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&BatchingContext](FMassExecutionContext& Context)
		{
			const TArrayView<FMassLightRenderStateFragment> RenderStateFragments = Context.GetMutableFragmentView<FMassLightRenderStateFragment>();
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();

			if (BatchingContext.IsSet())
			{
				BatchingContext->Reserve(Context.GetNumEntities());
				for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
				{
					FMassLightRenderStateFragment& RenderStateFragment = RenderStateFragments[*EntityIt];
					if (RenderStateFragment.SceneProxy || !RenderStateFragment.bShouldCreateRenderState)
					{
						continue;
					}

					// FLightSceneProxy's constructor asserts on both of these, and neither can come from the fragments.
					FMassLocalLightRenderStateHelper& Helper = RenderStateFragment.GetRenderStateHelper();
					FLocalLightSceneProxyDesc& Desc = Helper.GetLocalLightSceneProxyDesc();
					Desc.SceneInterface = BatchingContext->GetScene();
					Desc.LightComponentId = RenderStateFragment.LightComponentId;

					// The scene stamps this transform onto the proxy inside BatchAddLights, and removal later keys on the proxy alone.
					RenderStateFragment.SceneProxy = Helper.CreateSceneProxy();
					BatchingContext->Add(FLightSceneDesc{ .Transform = TransformFragments[*EntityIt].GetTransform(), .SceneProxy = RenderStateFragment.SceneProxy });
				}
			}

			// Tagged either way: a light that should not render still needs to leave this query.
			// A later property change re-clears the tag through the update path.
			Context.Defer().AddTag<FMassLightSceneProxyCreatedTag>(Context.GetEntities());
		});
	// The context flushes as it goes out of scope, on the game thread the pass runs on.
}

//----------------------------------------------------------------------//
// UMassLightUpdateRenderStateProcessor
//----------------------------------------------------------------------//
UMassLightUpdateRenderStateProcessor::UMassLightUpdateRenderStateProcessor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bRequiresGameThreadExecution = true;
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ExecutionOrder.ExecuteInGroup = UE::Mass::ProcessorGroupNames::UpdateRenderState;
	ExecutionOrder.ExecuteAfter.Add(UE::Mass::ProcessorGroupNames::SetupRenderState);
}

void UMassLightUpdateRenderStateProcessor::InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager)
{
	Super::InitializeInternal(Owner, EntityManager);

	if (const UWorld* World = GetWorld())
	{
		if (UMassSignalSubsystem* SignalSubsystem = World->GetSubsystem<UMassSignalSubsystem>())
		{
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::TransformChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::LightDynamicPropertyChanged);
			SubscribeToSignal(*SignalSubsystem, UE::Mass::Signals::LightRenderStateInvalidated);
		}
	}
}

void UMassLightUpdateRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadWrite);
	EntityQuery.AddRequirement<FMassLightFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassLightRadianceFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FMassLightInfluenceFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	EntityQuery.AddConstSharedRequirement<FMassLightAssetsFragment>(EMassFragmentPresence::Optional);
}

void UMassLightUpdateRenderStateProcessor::SignalEntities(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext, FMassSignalNameLookup& EntitySignals)
{
	// A light entity without a scene never got a proxy, but its helper still tracks the light type and its desc the authored values.
	// The pass runs without a destroy batch so a type change still drops the stale helper and a refresh still lands in the desc.
	FSceneInterface* Scene = UE::MassEngine::GetScene(EntityManager);
	TOptional<FMassDestroyRenderStateContext> DestroyContext;
	if (Scene)
	{
		DestroyContext.Emplace(Scene);
	}

	// Everything this pass pushes to the scene goes in three batches: one removal per kind, one transform update and one colour update.
	// UMassSignalProcessorBase calls SignalEntities once per signalled archetype, so the batches span the entities of one archetype, not the frame.
	TArray<FLightSceneDesc> TransformUpdates;
	TArray<FLightSceneColorDesc> ColorUpdates;

	TArray<FName> SignalsForEntity;
	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&EntitySignals, &SignalsForEntity, DestroyContext = DestroyContext.GetPtrOrNull(), &TransformUpdates, &ColorUpdates](FMassExecutionContext& Context)
		{
			const TArrayView<FMassLightRenderStateFragment> RenderStateFragments = Context.GetMutableFragmentView<FMassLightRenderStateFragment>();
			const TConstArrayView<FMassLightFragment> LightFragments = Context.GetFragmentView<FMassLightFragment>();
			const TConstArrayView<FMassLightRadianceFragment> RadianceFragments = Context.GetFragmentView<FMassLightRadianceFragment>();
			const TConstArrayView<FMassLightInfluenceFragment> InfluenceFragments = Context.GetFragmentView<FMassLightInfluenceFragment>();
			const TConstArrayView<FTransformFragment> TransformFragments = Context.GetFragmentView<FTransformFragment>();
			const FMassLightAssetsFragment* AssetsFragment = Context.GetConstSharedFragmentPtr<FMassLightAssetsFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				const FMassEntityHandle Entity = Context.GetEntity(*EntityIt);
				SignalsForEntity.Reset();
				EntitySignals.GetSignalsForEntity(Entity, SignalsForEntity);

				FMassLightRenderStateFragment& RenderStateFragment = RenderStateFragments[*EntityIt];
				FMassLocalLightRenderStateHelper& Helper = RenderStateFragment.GetRenderStateHelper();

				if (SignalsForEntity.Contains(UE::Mass::Signals::LightRenderStateInvalidated))
				{
					// The helper is fixed per light type; a pure TransformChanged never reads the cold fragment, the two refreshing branches check it first.
					if (!UE::MassEngine::Light::Private::LightTypeMatchesHelper(LightFragments[*EntityIt], Helper))
					{
						UE::MassEngine::Light::Private::DropRenderState(Context, Entity, RenderStateFragment, DestroyContext);
						continue;
					}

					UE::MassEngine::Light::Private::RefreshRenderState(Helper, RenderStateFragment, LightFragments[*EntityIt], RadianceFragments[*EntityIt]
						, InfluenceFragments[*EntityIt], AssetsFragment);
					UE::MassEngine::Light::Private::ScheduleRebuild(Context, Entity, RenderStateFragment, DestroyContext);
					continue;
				}

				// A radiance change updates the live proxy in place when the helper can, so a flickering light keeps its shadow history like a ULightComponent does.
				// Otherwise it rebuilds like an invalidation.
				if (SignalsForEntity.Contains(UE::Mass::Signals::LightDynamicPropertyChanged))
				{
					if (!UE::MassEngine::Light::Private::LightTypeMatchesHelper(LightFragments[*EntityIt], Helper))
					{
						UE::MassEngine::Light::Private::DropRenderState(Context, Entity, RenderStateFragment, DestroyContext);
						continue;
					}

					FLightSceneColorDesc ColorUpdate;
					if (Helper.TryBuildRadianceUpdate(RenderStateFragment, LightFragments[*EntityIt], RadianceFragments[*EntityIt], InfluenceFragments[*EntityIt]
						, AssetsFragment, ColorUpdate))
					{
						ColorUpdates.Add(ColorUpdate);
					}
					else
					{
						// With neither a proxy to drop nor one to create, the refreshed desc is all the change amounts to.
						const bool bCreates = UE::MassEngine::Light::Private::RefreshRenderState(Helper, RenderStateFragment, LightFragments[*EntityIt]
							, RadianceFragments[*EntityIt], InfluenceFragments[*EntityIt], AssetsFragment);
						if (RenderStateFragment.SceneProxy || bCreates)
						{
							UE::MassEngine::Light::Private::ScheduleRebuild(Context, Entity, RenderStateFragment, DestroyContext);
						}
						continue;
					}
				}

				// The desc holds no transform, so a move touches nothing but the live proxy.
				if (RenderStateFragment.SceneProxy && SignalsForEntity.Contains(UE::Mass::Signals::TransformChanged))
				{
					TransformUpdates.Add(FLightSceneDesc{ .Transform = TransformFragments[*EntityIt].GetTransform(), .SceneProxy = RenderStateFragment.SceneProxy });
				}
			}
		});

	if (Scene)
	{
		Scene->BatchUpdateLightTransforms(TransformUpdates);
		Scene->BatchUpdateLightColors(ColorUpdates);
	}
	else
	{
		checkf(TransformUpdates.IsEmpty() && ColorUpdates.IsEmpty(), TEXT("Only a live proxy queues an in-place update, and none exists without a scene"));
	}
}

//----------------------------------------------------------------------//
// UMassLightDestroyProxyProcessor
//----------------------------------------------------------------------//
UMassLightDestroyProxyProcessor::UMassLightDestroyProxyProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	ObservedTypes.Add(FMassLightRenderStateFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
	bRequiresGameThreadExecution = true;
}

void UMassLightDestroyProxyProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadWrite);
}

void UMassLightDestroyProxyProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	// No scene means no proxy was ever created, so only the helpers need dropping.
	TOptional<FMassDestroyRenderStateContext> BatchingContext;
	if (FSceneInterface* Scene = UE::MassEngine::GetScene(EntityManager))
	{
		BatchingContext.Emplace(Scene);
	}

	const bool bEntityDestroyed = UE::MassEngine::Mesh::IsDestroyEntityPass(ExecutionContext);

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[&BatchingContext, bEntityDestroyed](FMassExecutionContext& Context)
		{
			const TArrayView<FMassLightRenderStateFragment> RenderStateFragments = Context.GetMutableFragmentView<FMassLightRenderStateFragment>();

			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				FMassLightRenderStateFragment& RenderStateFragment = RenderStateFragments[*EntityIt];
				if (BatchingContext.IsSet())
				{
					RenderStateFragment.ReleaseSceneProxy(BatchingContext.GetValue());
				}
				checkf(!RenderStateFragment.SceneProxy, TEXT("A light cannot hold a proxy in a world without a scene"));
				RenderStateFragment.ResetRenderStateHelper();
			}

			if (!bEntityDestroyed)
			{
				Context.Defer().RemoveTag<FMassLightSceneProxyCreatedTag>(Context.GetEntities());
			}
		});
}

//----------------------------------------------------------------------//
// UMassLightDestroyRenderStateProcessor
//----------------------------------------------------------------------//
UMassLightDestroyRenderStateProcessor::UMassLightDestroyRenderStateProcessor()
	: EntityQuery(*this)
{
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::AllWorldModes);
	// Not FTransformFragment: SceneGraph entities all carry one, and observing it would dispatch this observer for every destroyed entity in the world.
	// A light that loses its transform keeps a proxy at its last position until one of the authored fragments goes too.
	ObservedTypes.Add(FMassLightFragment::StaticStruct());
	ObservedTypes.Add(FMassLightRadianceFragment::StaticStruct());
	ObservedTypes.Add(FMassLightInfluenceFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Remove;
}

void UMassLightDestroyRenderStateProcessor::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FMassLightRenderStateFragment>(EMassFragmentAccess::ReadOnly);
}

void UMassLightDestroyRenderStateProcessor::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& ExecutionContext)
{
	// On the destroy path UMassLightDestroyProxyProcessor already runs with the full composition.
	// The command buffer would drop these removals at flush time anyway.
	if (UE::MassEngine::Mesh::IsDestroyEntityPass(ExecutionContext))
	{
		return;
	}

	EntityQuery.ForEachEntityChunk(ExecutionContext,
		[](FMassExecutionContext& Context)
		{
			for (FMassExecutionContext::FEntityIterator EntityIt = Context.CreateEntityIterator(); EntityIt; ++EntityIt)
			{
				Context.Defer().PushCommand<FMassCommandRemoveFragments<FMassLightRenderStateFragment>>(Context.GetEntity(*EntityIt));
			}
		});
}
