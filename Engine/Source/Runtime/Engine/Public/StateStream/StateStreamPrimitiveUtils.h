// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCore.h"
#include "Rendering/MotionVectorSimulation.h"
#include "SceneInterface.h"
#include "StateStream/PrimitiveStateStream.h"
#include "StateStream/StateStreamGameInterface.h"
#include "StateStream/StateStreamSceneProxyUtils.h"

#include <type_traits>

/**
 * The primitive producers' side of the primitive state stream (the setup is described in StateStreamSceneProxyUtils.h).
 * Producers add and remove a primitive through AddSceneProxy / RemoveSceneProxy when the scene builds or takes its proxy, and through
 * CreateSceneProxy / ReleaseSceneProxy when they build it. The helpers create and release the entity, held by the primitive's
 * FPrimitiveSceneInfoData, around the scene's add and remove, which build and destroy what only the renderer can: the scene info, the
 * render resources. FPrimitiveSceneExtension adds the primitive when it consumes the entity's creation, and removes it when it consumes
 * the release, which the scene's remove command always runs ahead of.
 * A component written whole goes through the handle (SceneData.GetStateStreamHandle()); the updates here carry logic of their own. A
 * primitive without an entity (not in a renderer scene) ignores the writes.
 */
namespace UE::StateStream::Primitive
{
namespace Private
{
	/* The helpers' and the scene's side, not called by producers */

	/**
	 * A movable primitive's entity goes to the dynamic partition, with the entities written most ticks; static and stationary ones to the static one.
	 * The proxy keeps the mobility it was built with: a mobility change recreates the render state, hence the proxy and the entity.
	 */
	inline EEntityMobility GetEntityMobility(const FPrimitiveSceneProxy& SceneProxy)
	{
		return SceneProxy.IsOftenMoving() ? EEntityMobility::Dynamic : EEntityMobility::Static;
	}

	/** The mobility of a primitive's entity, created before the proxy is built (entity first): the component's or the desc's, which the proxy is
	 *  built with, or the proxy's when its producer built it beforehand. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	EEntityMobility GetEntityMobility(PrimitiveType* ScenePrimitive)
	{
		if (const FPrimitiveSceneProxy* SceneProxy = ScenePrimitive->GetSceneProxy())
		{
			return GetEntityMobility(*SceneProxy);
		}
		return UE::StateStream::GetEntityMobility(ScenePrimitive->GetMobility());
	}

	/** The object the motion vector simulation keys a component's previous transform on: the component itself. */
	inline UObject* GetPrimitiveUObject(UPrimitiveComponent* ScenePrimitive)
	{
		return ScenePrimitive;
	}

	/** The object the motion vector simulation keys a scene desc's previous transform on: the object the desc was made for. */
	inline UObject* GetPrimitiveUObject(FPrimitiveSceneDesc* ScenePrimitive)
	{
		return ScenePrimitive->PrimitiveUObject;
	}

	/** The source type of a primitive's entity: the one a scene desc's producer set (GetSourceTypeId<ProducerType>()), else the class of the
	 *  object it was made for. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	int32 GetPrimitiveTypeId(PrimitiveType* ScenePrimitive)
	{
		if constexpr (std::is_same_v<PrimitiveType, FPrimitiveSceneDesc>)
		{
			if (ScenePrimitive->SourceTypeId != 0)
			{
				return ScenePrimitive->SourceTypeId;
			}
		}
		const UObject* PrimitiveObject = GetPrimitiveUObject(ScenePrimitive);
		return PrimitiveObject ? GetClassTypeId(PrimitiveObject->GetClass()) : 0;
	}

	/** Catches primitives with bad bounds long before they reach the renderer. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	void CheckAndSanitizeBounds(FBoxSphereBounds& InOutWorldBounds, PrimitiveType* ScenePrimitive)
	{
		if (!ensureMsgf(!InOutWorldBounds.ContainsNaN(),
			TEXT("NaNs found on Bounds for Primitive %s: Owner: %s, Resource: %s, Level: %s, Origin: %s, BoxExtent: %s, SphereRadius: %f"),
			*ScenePrimitive->GetName(),
			*ScenePrimitive->GetSceneProxy()->GetOwnerName().ToString(),
			*ScenePrimitive->GetSceneProxy()->GetResourceName().ToString(),
			*ScenePrimitive->GetSceneProxy()->GetLevelName().ToString(),
			*InOutWorldBounds.Origin.ToString(),
			*InOutWorldBounds.BoxExtent.ToString(),
			InOutWorldBounds.SphereRadius
			))
		{
			InOutWorldBounds = FBoxSphereBounds(ForceInit);
		}
	}

	/** Publishes the primitive's current transform and bounds, the motion vector simulation's previous transform, and a pending teleport.
	 *  bSnapTransform: the renderer shows the transform as written, not blended from the previous tick's (FSnapTransformTag). A primitive
	 *  without an entity keeps its pending teleport for its add. */
	template<typename PrimitiveType>
	void PublishPrimitiveTransform(PrimitiveType* ScenePrimitive, const bool bSnapTransform = false)
	{
		FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
		const TStateStreamHandle<FEntity>& StateStreamHandle = SceneData.GetStateStreamHandle();
		if (!StateStreamHandle.IsHandleValid())
		{
			return;
		}

		FBoxSphereBounds WorldBounds = ScenePrimitive->Bounds;
		CheckAndSanitizeBounds(WorldBounds, ScenePrimitive);

		// Overwritten: the write needs no earlier value. Values captured: from closed code the writes run at commit, when the caller's locals
		// (a stack scene desc) are gone.
		const FBoxSphereBounds LocalBounds = ScenePrimitive->GetLocalBounds();
		const FMatrix LocalToWorld = ScenePrimitive->GetRenderMatrix();
		const FVector AttachmentRootPosition = ScenePrimitive->GetActorPositionForRenderer();
		StateStreamHandle.OverwriteComponentData([WorldBounds, LocalBounds, LocalToWorld, AttachmentRootPosition](FTransformComponent& ComponentData)
		{
			ComponentData.WorldBounds = WorldBounds;
			ComponentData.LocalBounds = LocalBounds;
			ComponentData.LocalToWorld = LocalToWorld;
			ComponentData.AttachmentRootPosition = AttachmentRootPosition;
		});

		// A teleport flagged while the primitive was out of the scene is kept for its add.
		if (SceneData.bRenderTransformTeleported)
		{
			SceneData.bRenderTransformTeleported = false;
			StateStreamHandle.TriggerTagData<FTeleportTag>();
		}
		if (bSnapTransform)
		{
			StateStreamHandle.TriggerTagData<FSnapTransformTag>();
		}

		const TOptional<FTransform> PreviousTransform = FMotionVectorSimulation::Get().GetPreviousTransform(GetPrimitiveUObject(ScenePrimitive));
		if (PreviousTransform.IsSet())
		{
			StateStreamHandle.OverwriteComponentData([PreviousLocalToWorld = PreviousTransform.GetValue().ToMatrixWithScale()](FPreviousTransformComponent& ComponentData)
			{
				ComponentData.PreviousLocalToWorld = PreviousLocalToWorld;
			});
		}
	}

	/** Gives the primitive's new entity the proxy the scene added, with its initial transform, previous transform and pending teleport:
	 *  FPrimitiveSceneExtension adds the primitive when it consumes the creation. In the tick that created the entity. */
	template<typename PrimitiveType>
	void SetPrimitiveProxy(PrimitiveType* ScenePrimitive)
	{
		ScenePrimitive->GetSceneData().GetStateStreamHandle().SetComponentData(FProxyComponent{ .SceneProxy = ScenePrimitive->GetSceneProxy() });
		PublishPrimitiveTransform(ScenePrimitive);
	}

	/** The primitive stream holding the scene data's entity, null without one: the write scopes off the game thread are taken from it. */
	inline IStateStream* FindPrimitiveStream(const FPrimitiveSceneInfoData& SceneData)
	{
		return SceneData.GetStateStreamHandle().GetStateStream();
	}

	/** The builder of a primitive added to PrimitiveScene, whose world's game producer creates its entity: a lookup, so not from the producers
	 *  whose creations run on a worker (FastGeo), which pass the builder they made. */
	inline FGameProxyBuilder MakeSceneBuilder(FSceneInterface& PrimitiveScene)
	{
		return FGameProxyBuilder{ .ProxyScene = &PrimitiveScene, .GameProducer = GetGameProducer(PrimitiveScene.GetWorld()) };
	}

	/** Creates the entities, has the scene add the primitives, then gives each one added its proxy, all in one tick (entity first: the scene's
	 *  proxy build can write the entity). An entity whose primitive got no proxy is released in the tick that created it. */
	template<typename PrimitiveType>
	void AddScenePrimitives(const FGameProxyBuilder ProxyBuilder, TArrayView<PrimitiveType*> ScenePrimitives)
	{
		FStreamWriteScope WriteScope(ProxyBuilder.GameProducer);
		FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
		if (ProxyBuilder.GameProducer)
		{
			for (PrimitiveType* ScenePrimitive : ScenePrimitives)
			{
				FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
				ProxyBuilder.GameProducer->CreateEntityData(SceneData.GetStateStreamHandle(), FEntity{ .PrimitiveComponentId = SceneData.PrimitiveSceneId },
					GetPrimitiveTypeId(ScenePrimitive), GetEntityMobility(ScenePrimitive));
			}
		}

		ProxyBuilder.ProxyScene->BatchAddPrimitives(ScenePrimitives);

		for (PrimitiveType* ScenePrimitive : ScenePrimitives)
		{
			TStateStreamHandle<FEntity>& StateStreamHandle = ScenePrimitive->GetSceneData().GetStateStreamHandle();
			if (!StateStreamHandle.IsHandleValid())
			{
				continue;
			}
			if (ScenePrimitive->GetSceneProxy())
			{
				SetPrimitiveProxy(ScenePrimitive);
			}
			else
			{
				StateStreamHandle.ReleaseEntityData();
			}
		}
	}

	/** Has the scene remove the primitives, which destroys their resources, then releases their entities in the same tick: the renderer
	 *  removes each primitive when it consumes the release, after the remove command ran. */
	template<typename PrimitiveType>
	void RemoveScenePrimitives(FSceneInterface& PrimitiveScene, TArrayView<PrimitiveType*> ScenePrimitives)
	{
		// Every primitive entity is on the one primitive stream: the first one found gives the scope.
		IStateStream* PrimitiveStream = nullptr;
		for (int32 PrimitiveIndex = 0; !PrimitiveStream && PrimitiveIndex < ScenePrimitives.Num(); ++PrimitiveIndex)
		{
			PrimitiveStream = FindPrimitiveStream(ScenePrimitives[PrimitiveIndex]->GetSceneData());
		}
		FStreamWriteScope WriteScope(PrimitiveStream);

		PrimitiveScene.BatchRemovePrimitives(ScenePrimitives);

		for (PrimitiveType* ScenePrimitive : ScenePrimitives)
		{
			ScenePrimitive->GetSceneData().GetStateStreamHandle().ReleaseEntityData();
		}
	}
}

	/*
	 * The helpers below can be called off the game thread (FastGeo's async render state jobs, the concurrent end-of-frame render state tasks),
	 * never from the render thread: a release from there would land in a tick the game thread has yet to close, after its remove command ran.
	 * Each writes the entity, and enqueues the render command paired with it, in one write scope, so the game producer never seals in between
	 * and the renderer always runs the command before it consumes the write. Each opens an FStreamWriteScope: the adds on the world's game
	 * producer, as there is no entity yet; the removes and updates from the entity's stream. On the game thread it opens nothing.
	 */

	/** Adds the component to the scene, which builds its proxy. Pairs with RemoveSceneProxy. */
	inline void AddSceneProxy(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		// The bulk reregister context adds it with its batch.
		if (!ScenePrimitive->bBulkReregister)
		{
			Private::AddScenePrimitives(Private::MakeSceneBuilder(PrimitiveScene), MakeArrayView(&ScenePrimitive, 1));
		}
	}

	/** Adds the scene desc's primitive to the scene, which builds its proxy through the desc's component interface when the desc has none. The
	 *  producer sets the desc's SourceTypeId to GetSourceTypeId<ProducerType>(), or leaves it 0 for its UObject's class. Pairs with RemoveSceneProxy. */
	inline void AddSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc* SceneDesc)
	{
		if (!SceneDesc->bBulkReregister)
		{
			Private::AddScenePrimitives(Private::MakeSceneBuilder(PrimitiveScene), MakeArrayView(&SceneDesc, 1));
		}
	}

	/** Adds the components to the scene in one batch (the bulk reregister). Pairs with RemoveSceneProxies. */
	inline void AddSceneProxies(FSceneInterface& PrimitiveScene, TArrayView<UPrimitiveComponent*> ScenePrimitives)
	{
		Private::AddScenePrimitives(Private::MakeSceneBuilder(PrimitiveScene), ScenePrimitives);
	}

	/** Entity first, for a proxy its producer builds itself: creates the primitive's entity, runs BuildFunc(), which builds the proxy, sets it in
	 *  the desc's scene data and returns it, and may write the entity (an instance data flush), then adds the desc's primitive with it. SceneDesc
	 *  is filled but for its proxy, which this sets. A build returning no proxy releases the entity; without an entity (no state stream on the
	 *  world) nothing is built. Returns the proxy. Pairs with ReleaseSceneProxy. */
	template<typename BuildFunction>
	FPrimitiveSceneProxy* CreateSceneProxy(const FGameProxyBuilder ProxyBuilder, FPrimitiveSceneDesc& SceneDesc, BuildFunction&& BuildFunc)
	{
		FStreamWriteScope WriteScope(ProxyBuilder.GameProducer);
		FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
		FPrimitiveSceneInfoData& SceneData = SceneDesc.GetSceneData();
		TStateStreamHandle<FEntity>& StateStreamHandle = SceneData.GetStateStreamHandle();
		if (ProxyBuilder.GameProducer)
		{
			ProxyBuilder.GameProducer->CreateEntityData(StateStreamHandle, FEntity{ .PrimitiveComponentId = SceneData.PrimitiveSceneId },
				Private::GetPrimitiveTypeId(&SceneDesc), Private::GetEntityMobility(&SceneDesc));
		}
		if (!StateStreamHandle.IsHandleValid())
		{
			return nullptr;
		}

		FPrimitiveSceneProxy* SceneProxy = BuildFunc();
		if (!SceneProxy)
		{
			StateStreamHandle.ReleaseEntityData();
			return nullptr;
		}

		SceneDesc.SceneProxy = SceneProxy;
		if (!SceneDesc.bBulkReregister)
		{
			FPrimitiveSceneDesc* AddedDesc = &SceneDesc;
			Private::AddScenePrimitives(ProxyBuilder, MakeArrayView(&AddedDesc, 1));
		}
		return SceneProxy;
	}

	/** Removes the component from the scene: the scene destroys its proxy's resources, then its entity is released. */
	inline void RemoveSceneProxy(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		// The bulk reregister context removes it with its batch.
		if (!ScenePrimitive->bBulkReregister)
		{
			Private::RemoveScenePrimitives(PrimitiveScene, MakeArrayView(&ScenePrimitive, 1));
		}
	}

	/** Removes the scene desc's primitive from the scene: the scene destroys its proxy's resources, then its entity is released. */
	inline void RemoveSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc* SceneDesc)
	{
		if (!SceneDesc->bBulkReregister)
		{
			Private::RemoveScenePrimitives(PrimitiveScene, MakeArrayView(&SceneDesc, 1));
		}
	}

	/** Removes the components from the scene in one batch (the bulk reregister). */
	inline void RemoveSceneProxies(FSceneInterface& PrimitiveScene, TArrayView<UPrimitiveComponent*> ScenePrimitives)
	{
		Private::RemoveScenePrimitives(PrimitiveScene, ScenePrimitives);
	}

	/** Takes the primitive's entity and proxy out of its scene data, which is left empty (a new proxy may be created at once), to remove
	 *  later with ReleaseSceneProxies: batching producers (FMassDestroyRenderStateContext, FFastGeoDestroyRenderStateContext) gather these. */
	inline FPrimitiveProxyRelease TakeProxyRelease(FPrimitiveSceneInfoData& SceneData)
	{
		FPrimitiveProxyRelease ProxyRelease{ MoveTemp(SceneData.GetStateStreamHandle()), SceneData.SceneProxy };
		SceneData.SceneProxy = nullptr;
		return ProxyRelease;
	}

	/** Removes proxies their producers built, in one batch: the scene destroys their resources, then deletes them at its next update, and
	 *  their entities are released. */
	inline void ReleaseSceneProxies(FSceneInterface& PrimitiveScene, TArray<FPrimitiveProxyRelease>&& ProxyReleases)
	{
		// Every primitive entity is on the one primitive stream: the first one found gives the scope.
		IStateStream* PrimitiveStream = nullptr;
		for (int32 ReleaseIndex = 0; !PrimitiveStream && ReleaseIndex < ProxyReleases.Num(); ++ReleaseIndex)
		{
			PrimitiveStream = ProxyReleases[ReleaseIndex].EntityHandle.GetStateStream();
		}
		FStreamWriteScope WriteScope(PrimitiveStream);

		PrimitiveScene.BatchRemovePrimitives(ProxyReleases);

		for (FPrimitiveProxyRelease& ProxyRelease : ProxyReleases)
		{
			ProxyRelease.EntityHandle.ReleaseEntityData();
		}
	}

	/** Removes the proxy its producer built, held by the scene data: a batch of one (see ReleaseSceneProxies). Pairs with CreateSceneProxy. */
	inline void ReleaseSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneInfoData& SceneData)
	{
		TArray<FPrimitiveProxyRelease> ProxyReleases;
		ProxyReleases.Add(TakeProxyRelease(SceneData));
		ReleaseSceneProxies(PrimitiveScene, MoveTemp(ProxyReleases));
	}

namespace Private
{
	/** See the typed UpdatePrimitiveTransform overloads. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	void UpdatePrimitiveTransform(FSceneInterface& PrimitiveScene, PrimitiveType* ScenePrimitive, const bool bSnapTransform)
	{
		SCOPE_CYCLE_COUNTER(STAT_UpdatePrimitiveTransformGT);
		if (!ScenePrimitive->GetSceneProxy())
		{
			AddSceneProxy(PrimitiveScene, ScenePrimitive);
			return;
		}

		FStreamWriteScope WriteScope(FindPrimitiveStream(ScenePrimitive->GetSceneData()));
		if (ScenePrimitive->ShouldRecreateProxyOnUpdateTransform())
		{
			// The Remove/Add sequence rebuilds the proxy through the component interface, with a new entity.
			check(ScenePrimitive->GetPrimitiveComponentInterface());
			RemoveSceneProxy(PrimitiveScene, ScenePrimitive);
			AddSceneProxy(PrimitiveScene, ScenePrimitive);
		}
		else
		{
			PublishPrimitiveTransform(ScenePrimitive, bSnapTransform);
		}
	}

	/** See the typed UpdatePrimitiveInstances overloads. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	void UpdatePrimitiveInstances(FSceneInterface& PrimitiveScene, PrimitiveType* ScenePrimitive)
	{
		SCOPE_CYCLE_COUNTER(STAT_UpdatePrimitiveInstanceGT);
		if (!ScenePrimitive->GetSceneProxy())
		{
			AddSceneProxy(PrimitiveScene, ScenePrimitive);
			return;
		}

		const TStateStreamHandle<FEntity>& StateStreamHandle = ScenePrimitive->GetSceneData().GetStateStreamHandle();
		if (!StateStreamHandle.IsHandleValid())
		{
			return;
		}
		FStreamWriteScope WriteScope(StateStreamHandle.GetStateStream());

		// The bounds only: the transform comes from the transform updates. A producer whose desc a world origin shift left stale
		// (batched decals) would otherwise move its primitive back.
		FBoxSphereBounds WorldBounds = ScenePrimitive->Bounds;
		CheckAndSanitizeBounds(WorldBounds, ScenePrimitive);
		StateStreamHandle.OverwriteComponentData([WorldBounds, LocalBounds = FBoxSphereBounds(ScenePrimitive->GetLocalBounds())](FInstanceBoundsComponent& ComponentData)
		{
			ComponentData.WorldBounds = WorldBounds;
			ComponentData.LocalBounds = LocalBounds;
		});

		// A transform this thread wrote earlier in the tick (a component sends its transform before its instances) is written again, with
		// the bounds as the instances left them: the scene applies the transform's bounds after the instance bounds. Rewritten from the
		// same state as that write, so a desc a world shift left stale is not published by the instance update alone.
		if (StateStreamHandle.template IsComponentDirty<FTransformComponent>())
		{
			PublishPrimitiveTransform(ScenePrimitive);
		}

		// The instances are placed for the primitive's current transform and don't blend: the transform written in this tick, before or
		// after them, shows as written (a tag applies to its whole tick)
		StateStreamHandle.template TriggerTagData<FSnapTransformTag>();
	}
}

	/** Moves the component, re-adds it when its proxy must be rebuilt on a move, or adds it when it is not in the scene yet. */
	inline void UpdatePrimitiveTransform(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		Private::UpdatePrimitiveTransform(PrimitiveScene, ScenePrimitive, false);
	}

	/** Moves the scene desc's primitive, re-adds it when its proxy must be rebuilt on a move, or adds it when it is not in the scene yet.
	 *  bSnapTransform: the renderer shows the new transform without blending from the previous tick's (FSnapTransformTag). */
	inline void UpdatePrimitiveTransform(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc* ScenePrimitive, const bool bSnapTransform = false)
	{
		Private::UpdatePrimitiveTransform(PrimitiveScene, ScenePrimitive, bSnapTransform);
	}

	/** The component's proxy re-reads its instances, or the component is added when it is not in the scene yet. */
	inline void UpdatePrimitiveInstances(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		Private::UpdatePrimitiveInstances(PrimitiveScene, ScenePrimitive);
	}

	/** The scene desc's proxy re-reads its instances, or its primitive is added when it is not in the scene yet. */
	inline void UpdatePrimitiveInstances(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc* ScenePrimitive)
	{
		Private::UpdatePrimitiveInstances(PrimitiveScene, ScenePrimitive);
	}

	/** Has a GPU scene writer fill the primitive's instance data. WriterType is FGPUSceneWriteDelegate (Renderer): it runs once, in the GPU
	 *  scene update consuming the write. */
	template<typename WriterType>
	void UpdateComputeInstances(const FPrimitiveSceneInfoData& SceneData, WriterType&& GPUSceneWriter)
	{
		SCOPE_CYCLE_COUNTER(STAT_UpdatePrimitiveInstanceFromComputeGT);
		SceneData.GetStateStreamHandle().OverwriteComponentData(
			[SharedWriter = MakeShared<std::decay_t<WriterType>>(Forward<WriterType>(GPUSceneWriter))](FInstanceComputeComponent& ComponentData)
		{
			ComponentData.GPUSceneWriter = SharedWriter;
		});
	}
}
