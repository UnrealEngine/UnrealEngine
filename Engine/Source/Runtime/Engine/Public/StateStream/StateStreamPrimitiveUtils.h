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
 * Producers add and remove a primitive through CreateSceneProxy / ReleaseSceneProxy, which go through the scene: it builds the primitive's
 * scene info, then creates the entity with the proxy, held by the primitive's FPrimitiveSceneInfoData. FPrimitiveSceneExtension adds the
 * primitive when it consumes the entity's creation, and removes it when it consumes the release, which the scene's remove command always
 * runs ahead of.
 * The updates are named after the FSceneInterface functions they replace; a primitive without an entity (not in a renderer scene) ignores them.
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
		return ScenePrimitive->GetMobility() == EComponentMobility::Movable ? EEntityMobility::Dynamic : EEntityMobility::Static;
	}

	/** The source type of a component's entity: its class. */
	inline int32 GetPrimitiveSourceTypeId(UPrimitiveComponent* ScenePrimitive)
	{
		return GetClassSourceTypeId(ScenePrimitive->GetClass());
	}

	/** The source type of a scene desc's entity: the one its producer set, else the class of the object it was made for. */
	inline int32 GetPrimitiveSourceTypeId(FPrimitiveSceneDesc* ScenePrimitive)
	{
		if (ScenePrimitive->SourceTypeId != 0)
		{
			return ScenePrimitive->SourceTypeId;
		}
		return ScenePrimitive->PrimitiveUObject ? GetClassSourceTypeId(ScenePrimitive->PrimitiveUObject->GetClass()) : 0;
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

	/**
	 * Creates the entity of a primitive being added, before its proxy is built (entity first: the build can write it, as an instance data flush
	 * does). SetPrimitiveProxy gives it the proxy in the same tick; a build returning no proxy releases it. Called by the scene's add, and by
	 * CreateSceneProxy for a proxy its producer builds. False when no entity was created: nothing would add the primitive to the renderer.
	 * PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc.
	 */
	template<typename PrimitiveType>
	bool CreatePrimitiveEntity(FStateStreamProducer& GameProducer, PrimitiveType* ScenePrimitive)
	{
		FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
		return UE::StateStream::Private::CreateSceneEntity(GameProducer, SceneData.GetStateStreamHandle(),
			FEntity{ .PrimitiveComponentId = SceneData.PrimitiveSceneId }, GetPrimitiveSourceTypeId(ScenePrimitive), GetEntityMobility(ScenePrimitive));
	}

	/**
	 * Gives the primitive's new entity its built proxy, its initial transform, previous transform and pending teleport: FPrimitiveSceneExtension
	 * adds the primitive when it consumes the creation. Called by the scene's add only (FScene::BatchAddPrimitivesInternal), in the tick that
	 * created the entity. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc.
	 */
	template<typename PrimitiveType>
	void SetPrimitiveProxy(PrimitiveType* ScenePrimitive, FPrimitiveSceneProxy* SceneProxy, const FBoxSphereBounds& WorldBounds)
	{
		FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
		TStateStreamHandle<FEntity>& StateStreamHandle = SceneData.GetStateStreamHandle();
		UE::StateStream::Private::SetEntityProxy<FProxyComponent>(StateStreamHandle, SceneProxy);

		// The writes capture values: from closed code they run at commit, when the caller's locals (a stack scene desc, the bounds) are gone.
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

		// A teleport flagged while the primitive was out of the scene, kept for its add.
		if (SceneData.bRenderTransformTeleported)
		{
			SceneData.bRenderTransformTeleported = false;
			StateStreamHandle.TriggerTagData<FTeleportTag>();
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

	/** Releases the entity, and returns its index when the release reaches no stream (released once the world's state stream subsystem
	 *  deinitialized), for the scene's remove command to take the primitive out itself; INDEX_NONE otherwise, as the renderer removes it
	 *  when it consumes the release. Called by the scene's removes. */
	inline int32 ReleaseEntityHandle(TStateStreamHandle<FEntity>& EntityHandle)
	{
		const int32 StreamlessIndex = EntityHandle.IsHandleValid() && !EntityHandle.GetStateStream() ? int32(EntityHandle.GetEntityIndex()) : INDEX_NONE;
		EntityHandle.ReleaseEntityData();
		return StreamlessIndex;
	}

	/** The primitive's entity: null while the primitive is not in a renderer scene. */
	inline const TStateStreamHandle<FEntity>* FindEntityHandle(const FPrimitiveSceneInfoData& SceneData)
	{
		const TStateStreamHandle<FEntity>& StateStreamHandle = SceneData.GetStateStreamHandle();
		return StateStreamHandle.IsHandleValid() ? &StateStreamHandle : nullptr;
	}

	/** The primitive stream holding the scene data's entity, null without one: the write scopes off the game thread are taken from it. */
	inline IStateStream* FindPrimitiveStream(const FPrimitiveSceneInfoData& SceneData)
	{
		return SceneData.GetStateStreamHandle().GetStateStream();
	}
}

	/*
	 * The helpers below can be called off the game thread (FastGeo's async render state jobs, the concurrent end-of-frame render state tasks),
	 * never from the render thread: a release from there would land in a tick the game thread has yet to close, after its remove command ran.
	 * Each writes the entity, and enqueues the render command paired with it, in one write scope, so the game producer never seals in between
	 * and the renderer always runs the command before it consumes the write. Each opens an FStreamWriteScope: the adds on the world's game
	 * producer, as there is no entity yet; the removes and updates from the entity's stream. On the game thread it opens nothing.
	 * The scene takes a removed primitive out when it consumes the release, which the remove command always runs ahead of.
	 */

	/** Adds the component to the scene: the scene creates its entity, then builds its proxy. */
	inline void CreateSceneProxy(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		FStreamWriteScope WriteScope(GetGameProducer(PrimitiveScene.GetWorld()));
		PrimitiveScene.AddPrimitive(ScenePrimitive);
	}

	/** Adds the scene desc's primitive to the scene: the scene creates its entity, then builds its proxy through the desc's component interface
	 *  when the desc has no proxy, or takes the one its producer built beforehand. The producer keeps its pointers to a proxy it built, so a
	 *  scene that can't create the entity (no state stream on its world, which FindSceneProducer ensures on) stops there rather than delete it.
	 *  The producer sets the desc's SourceTypeId to GetSourceTypeId<ProducerClass>(). */
	inline void CreateSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc& SceneDesc)
	{
		FStreamWriteScope WriteScope(GetGameProducer(PrimitiveScene.GetWorld()));
		PrimitiveScene.AddPrimitive(&SceneDesc);
	}

	/** Entity first, for a proxy its producer builds itself: creates the primitive's entity, runs BuildFunc(), which builds the proxy, sets it in
	 *  the desc's scene data and returns it, and may write the entity (an instance data flush), then adds the desc's primitive with it. SceneDesc
	 *  is filled but for its proxy, which this sets. A build returning no proxy releases the entity; without an entity (no state stream on the
	 *  world) nothing is built. Returns the proxy. */
	template<typename BuildFunction>
	FPrimitiveSceneProxy* CreateSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc& SceneDesc, BuildFunction&& BuildFunc)
	{
		FStreamWriteScope WriteScope(GetGameProducer(PrimitiveScene.GetWorld()));
		FStateStreamProducer* GameProducer = FindSceneProducer(&PrimitiveScene);
		if (!GameProducer || !Private::CreatePrimitiveEntity(*GameProducer, &SceneDesc))
		{
			return nullptr;
		}

		FPrimitiveSceneProxy* SceneProxy = BuildFunc();
		if (!SceneProxy)
		{
			SceneDesc.GetSceneData().GetStateStreamHandle().ReleaseEntityData();
			return nullptr;
		}

		SceneDesc.SceneProxy = SceneProxy;
		PrimitiveScene.AddPrimitive(&SceneDesc);
		return SceneProxy;
	}

	/** Adds the components to the scene in one batch. */
	inline void CreateSceneProxies(FSceneInterface& PrimitiveScene, TArrayView<UPrimitiveComponent*> ScenePrimitives)
	{
		FStreamWriteScope WriteScope(GetGameProducer(PrimitiveScene.GetWorld()));
		PrimitiveScene.BatchAddPrimitives(ScenePrimitives);
	}

	/** Removes the component from the scene: the scene releases its proxy and its entity. */
	inline void ReleaseSceneProxy(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		FStreamWriteScope WriteScope(Private::FindPrimitiveStream(ScenePrimitive->GetSceneData()));
		PrimitiveScene.RemovePrimitive(ScenePrimitive);
	}

	/** Removes the scene desc's primitive from the scene: the scene releases its proxy and its entity. */
	inline void ReleaseSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneDesc& SceneDesc)
	{
		FStreamWriteScope WriteScope(Private::FindPrimitiveStream(SceneDesc.GetSceneData()));
		PrimitiveScene.RemovePrimitive(&SceneDesc);
	}

	/** Removes the components from the scene in one batch. */
	inline void ReleaseSceneProxies(FSceneInterface& PrimitiveScene, TArrayView<UPrimitiveComponent*> ScenePrimitives)
	{
		// Every primitive entity is on the one primitive stream: the first one found gives the scope.
		IStateStream* PrimitiveStream = nullptr;
		for (int32 PrimitiveIndex = 0; !PrimitiveStream && PrimitiveIndex < ScenePrimitives.Num(); ++PrimitiveIndex)
		{
			PrimitiveStream = Private::FindPrimitiveStream(ScenePrimitives[PrimitiveIndex]->GetSceneData());
		}
		FStreamWriteScope WriteScope(PrimitiveStream);
		PrimitiveScene.BatchRemovePrimitives(ScenePrimitives);
	}

	/** Takes the primitive's entity and proxy out of its scene data, which is left empty (a new proxy may be created at once), to remove
	 *  later with ReleaseSceneProxies: batching producers (FMassDestroyRenderStateContext, FFastGeoDestroyRenderStateContext) gather these. */
	inline FPrimitiveProxyRelease TakeProxyRelease(FPrimitiveSceneInfoData& SceneData)
	{
		FPrimitiveProxyRelease ProxyRelease{ MoveTemp(SceneData.GetStateStreamHandle()), SceneData.SceneProxy };
		SceneData.SceneProxy = nullptr;
		return ProxyRelease;
	}

	/** Removes proxies their producers built, in one batch: the scene releases their entities and destroys their resources, then deletes
	 *  them at its next update. */
	inline void ReleaseSceneProxies(FSceneInterface& PrimitiveScene, TArray<FPrimitiveProxyRelease>&& ProxyReleases)
	{
		// Every primitive entity is on the one primitive stream: the first one found gives the scope.
		IStateStream* PrimitiveStream = nullptr;
		for (int32 ReleaseIndex = 0; !PrimitiveStream && ReleaseIndex < ProxyReleases.Num(); ++ReleaseIndex)
		{
			PrimitiveStream = ProxyReleases[ReleaseIndex].EntityHandle.GetStateStream();
		}
		FStreamWriteScope WriteScope(PrimitiveStream);
		PrimitiveScene.BatchRemovePrimitives(MoveTemp(ProxyReleases));
	}

	/** Removes the proxy its producer built, held by the scene data: a batch of one (see ReleaseSceneProxies). */
	inline void ReleaseSceneProxy(FSceneInterface& PrimitiveScene, FPrimitiveSceneInfoData& SceneData)
	{
		TArray<FPrimitiveProxyRelease> ProxyReleases;
		ProxyReleases.Add(TakeProxyRelease(SceneData));
		ReleaseSceneProxies(PrimitiveScene, MoveTemp(ProxyReleases));
	}

namespace Private
{
	/** Publishes the primitive's current transform and bounds, the motion vector simulation's previous transform, and a pending teleport.
	 *  bSnapTransform: the renderer shows the transform as written, not blended from the previous tick's (FSnapTransformTag). */
	template<typename PrimitiveType>
	void PublishPrimitiveTransform(PrimitiveType* ScenePrimitive, const bool bSnapTransform = false)
	{
		FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
		const TStateStreamHandle<FEntity>* StateStreamHandle = FindEntityHandle(SceneData);
		if (!StateStreamHandle)
		{
			return;
		}

		FBoxSphereBounds WorldBounds = ScenePrimitive->Bounds;
		CheckAndSanitizeBounds(WorldBounds, ScenePrimitive);

		// Overwritten: the write needs no earlier value. Values captured, as in CreatePrimitiveEntity.
		const FBoxSphereBounds LocalBounds = ScenePrimitive->GetLocalBounds();
		const FMatrix LocalToWorld = ScenePrimitive->GetRenderMatrix();
		const FVector AttachmentRootPosition = ScenePrimitive->GetActorPositionForRenderer();
		StateStreamHandle->OverwriteComponentData([WorldBounds, LocalBounds, LocalToWorld, AttachmentRootPosition](FTransformComponent& ComponentData)
		{
			ComponentData.WorldBounds = WorldBounds;
			ComponentData.LocalBounds = LocalBounds;
			ComponentData.LocalToWorld = LocalToWorld;
			ComponentData.AttachmentRootPosition = AttachmentRootPosition;
		});

		if (SceneData.bRenderTransformTeleported)
		{
			SceneData.bRenderTransformTeleported = false;
			StateStreamHandle->TriggerTagData<FTeleportTag>();
		}
		if (bSnapTransform)
		{
			StateStreamHandle->TriggerTagData<FSnapTransformTag>();
		}

		const TOptional<FTransform> PreviousTransform = FMotionVectorSimulation::Get().GetPreviousTransform(GetPrimitiveUObject(ScenePrimitive));
		if (PreviousTransform.IsSet())
		{
			StateStreamHandle->OverwriteComponentData([PreviousLocalToWorld = PreviousTransform.GetValue().ToMatrixWithScale()](FPreviousTransformComponent& ComponentData)
			{
				ComponentData.PreviousLocalToWorld = PreviousLocalToWorld;
			});
		}
	}

	/** See the typed UpdatePrimitiveTransform overloads. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	void UpdatePrimitiveTransform(FSceneInterface& PrimitiveScene, PrimitiveType* ScenePrimitive, const bool bSnapTransform)
	{
		SCOPE_CYCLE_COUNTER(STAT_UpdatePrimitiveTransformGT);
		// A primitive without a proxy has no entity: its add creates one on the world's game producer, whose tick the scope keeps open
		const bool bHasProxy = ScenePrimitive->GetSceneProxy() != nullptr;
		FStreamWriteScope WriteScope(bHasProxy ? FindPrimitiveStream(ScenePrimitive->GetSceneData()) : static_cast<IStateStream*>(nullptr));
		FStreamWriteScope AddScope(bHasProxy ? static_cast<FStateStreamProducer*>(nullptr) : GetGameProducer(PrimitiveScene.GetWorld()));

		if (!ScenePrimitive->GetSceneProxy())
		{
			PrimitiveScene.AddPrimitive(ScenePrimitive);
		}
		else if (ScenePrimitive->ShouldRecreateProxyOnUpdateTransform())
		{
			// The Remove/Add sequence rebuilds the proxy through the component interface, with a new entity.
			check(ScenePrimitive->GetPrimitiveComponentInterface());
			PrimitiveScene.RemovePrimitive(ScenePrimitive);
			PrimitiveScene.AddPrimitive(ScenePrimitive);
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
		// A primitive without a proxy has no entity: its add creates one on the world's game producer, whose tick the scope keeps open
		const bool bHasProxy = ScenePrimitive->GetSceneProxy() != nullptr;
		FStreamWriteScope WriteScope(bHasProxy ? FindPrimitiveStream(ScenePrimitive->GetSceneData()) : static_cast<IStateStream*>(nullptr));
		FStreamWriteScope AddScope(bHasProxy ? static_cast<FStateStreamProducer*>(nullptr) : GetGameProducer(PrimitiveScene.GetWorld()));

		if (!ScenePrimitive->GetSceneProxy())
		{
			PrimitiveScene.AddPrimitive(ScenePrimitive);
			return;
		}

		if (const TStateStreamHandle<FEntity>* StateStreamHandle = FindEntityHandle(ScenePrimitive->GetSceneData()))
		{
			// The bounds only: the transform comes from the transform updates. A producer whose desc a world origin shift left stale
			// (batched decals) would otherwise move its primitive back.
			FBoxSphereBounds WorldBounds = ScenePrimitive->Bounds;
			CheckAndSanitizeBounds(WorldBounds, ScenePrimitive);
			StateStreamHandle->OverwriteComponentData([WorldBounds, LocalBounds = FBoxSphereBounds(ScenePrimitive->GetLocalBounds())](FInstanceBoundsComponent& ComponentData)
			{
				ComponentData.WorldBounds = WorldBounds;
				ComponentData.LocalBounds = LocalBounds;
			});

			// A transform this thread wrote earlier in the tick (a component sends its transform before its instances) is written again, with
			// the bounds as the instances left them: the scene applies the transform's bounds after the instance bounds. Rewritten from the
			// same state as that write, so a desc a world shift left stale is not published by the instance update alone.
			if (StateStreamHandle->template IsComponentDirty<FTransformComponent>())
			{
				PublishPrimitiveTransform(ScenePrimitive);
			}

			// The instances are placed for the primitive's current transform and don't blend: the transform written in this tick, before or
			// after them, shows as written (a tag applies to its whole tick)
			StateStreamHandle->template TriggerTagData<FSnapTransformTag>();
		}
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

	/** Has a GPU scene writer fill the primitive's instance data. WriterType is FGPUSceneWriteDelegate (Renderer): it runs once, in the GPU scene update consuming the write. */
	template<typename WriterType>
	void UpdatePrimitiveInstancesFromCompute(const FPrimitiveSceneInfoData& SceneData, WriterType&& GPUSceneWriter)
	{
		SCOPE_CYCLE_COUNTER(STAT_UpdatePrimitiveInstanceFromComputeGT);

		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->OverwriteComponentData(
				[SharedWriter = MakeShared<std::decay_t<WriterType>>(Forward<WriterType>(GPUSceneWriter))](FInstanceComputeComponent& ComponentData)
			{
				ComponentData.GPUSceneWriter = SharedWriter;
			});
		}
	}

	/** Sets the distances between which the primitive's instances are drawn. */
	inline void UpdateInstanceCullDistance(FPrimitiveSceneInfoData& SceneData, const float StartCullDistance, const float EndCullDistance)
	{
		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->OverwriteComponentData([StartCullDistance, EndCullDistance](FInstanceCullDistanceComponent& ComponentData)
			{
				ComponentData.StartCullDistance = StartCullDistance;
				ComponentData.EndCullDistance = EndCullDistance;
			});
		}
	}

	/** Sets the distances between which the primitive is drawn. */
	inline void UpdatePrimitiveDrawDistance(FPrimitiveSceneInfoData& SceneData, const float MinDrawDistance, const float MaxDrawDistance,
		const float VirtualTextureMaxDrawDistance)
	{
		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->OverwriteComponentData([MinDrawDistance, MaxDrawDistance, VirtualTextureMaxDrawDistance](FDrawDistanceComponent& ComponentData)
			{
				ComponentData.MinDrawDistance = MinDrawDistance;
				ComponentData.MaxDrawDistance = MaxDrawDistance;
				ComponentData.VirtualTextureMaxDrawDistance = VirtualTextureMaxDrawDistance;
			});
		}
	}

	/** Sets how much the bounds used for the primitive's occlusion queries are enlarged. */
	inline void UpdatePrimitiveOcclusionBoundsSlack(FPrimitiveSceneInfoData& SceneData, const float OcclusionBoundsSlack)
	{
		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->OverwriteComponentData([OcclusionBoundsSlack](FOcclusionBoundsComponent& ComponentData)
			{
				ComponentData.OcclusionBoundsSlack = OcclusionBoundsSlack;
			});
		}
	}

	/** Sets the custom primitive data the primitive's materials read. CustomPrimitiveData must outlive the calling transaction (the primitive's
	 *  own data): from closed code the write runs at commit, and reads it then, which saves copying the array on every call. */
	inline void UpdateCustomPrimitiveData(FPrimitiveSceneInfoData& SceneData, const FCustomPrimitiveData& CustomPrimitiveData)
	{
		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->OverwriteComponentData([&CustomPrimitiveData](FCustomDataComponent& ComponentData)
			{
				ComponentData.CustomPrimitiveData = CustomPrimitiveData;
			});
		}
	}

	/** The distance field scene re-reads the primitive's distance field data (self shadow bias). */
	inline void UpdatePrimitiveDistanceFieldSceneData(FPrimitiveSceneInfoData& SceneData)
	{
		if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(SceneData))
		{
			StateStreamHandle->TriggerTagData<FDistanceFieldTag>();
		}
	}

	/** Publishes the lighting attachment root of the primitive and of every primitive attached below it in the scene: a new root moves the whole subtree. */
	inline void UpdatePrimitiveAttachment(FSceneInterface& PrimitiveScene, UPrimitiveComponent* ScenePrimitive)
	{
		TArray<USceneComponent*, TInlineAllocator<1>> ProcessStack;
		ProcessStack.Push(ScenePrimitive);

		while (ProcessStack.Num() > 0)
		{
			USceneComponent* CurrentComponent = ProcessStack.Pop(EAllowShrinking::No);
			if (CurrentComponent)
			{
				UPrimitiveComponent* CurrentPrimitive = Cast<UPrimitiveComponent>(CurrentComponent);
				if (CurrentPrimitive
					&& CurrentPrimitive->GetWorld()
					&& CurrentPrimitive->GetWorld()->Scene == &PrimitiveScene
					&& CurrentPrimitive->ShouldComponentAddToScene())
				{
					if (const TStateStreamHandle<FEntity>* StateStreamHandle = Private::FindEntityHandle(CurrentPrimitive->GetSceneData()))
					{
						const UPrimitiveComponent* LightingAttachmentRoot = CurrentPrimitive->GetLightingAttachmentRoot();
						const FPrimitiveComponentId RootComponentId = LightingAttachmentRoot && LightingAttachmentRoot != CurrentPrimitive
							? LightingAttachmentRoot->GetPrimitiveSceneId()
							: FPrimitiveComponentId();
						StateStreamHandle->OverwriteComponentData([RootComponentId](FLightingAttachmentComponent& ComponentData)
						{
							ComponentData.LightingAttachmentRoot = RootComponentId;
						});
					}
				}

				ProcessStack.Append(CurrentComponent->GetAttachChildren());
			}
		}
	}
}
