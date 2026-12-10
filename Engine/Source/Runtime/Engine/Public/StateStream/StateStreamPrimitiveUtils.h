// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * Producers add a primitive with CreateSceneProxy, whether the scene builds its proxy or they build it, and remove it with
 * ReleaseSceneProxy, given what holds the proxy: the component, the scene desc, or the scene data alone, one or a batch; a producer that
 * releases later makes the release first (MakeProxyRelease). The helpers create and release
 * the entity, held by the primitive's FPrimitiveSceneInfoData, around the scene's add and remove, which build and destroy what only the
 * renderer can: the scene info, the render resources. FPrimitiveSceneExtension adds the primitive when it consumes the entity's creation,
 * and removes it when it consumes the release, which the scene's remove command always runs ahead of.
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

	/** Creates each primitive's entity: its source type from its class or its desc's SourceTypeId, its mobility from the primitive. Without a
	 *  game producer (no renderer scene, no subscribed consumer) the handles stay invalid. PrimitiveType is UPrimitiveComponent or FPrimitiveSceneDesc. */
	template<typename PrimitiveType>
	void CreateEntityData(const FGameProxyBuilder ProxyBuilder, TArrayView<PrimitiveType*> ScenePrimitives)
	{
		if (!ProxyBuilder.GameProducer)
		{
			return;
		}
		for (PrimitiveType* ScenePrimitive : ScenePrimitives)
		{
			FPrimitiveSceneInfoData& SceneData = ScenePrimitive->GetSceneData();
			ProxyBuilder.GameProducer->CreateEntityData(SceneData.GetStateStreamHandle(), FEntity{ .PrimitiveComponentId = SceneData.PrimitiveSceneId },
				GetPrimitiveTypeId(ScenePrimitive), GetEntityMobility(ScenePrimitive));
		}
	}

	/** After the scene's add, in the tick that created the entities: gives each entity whose primitive got a proxy that proxy with its first
	 *  transform (SetPrimitiveProxy), and releases the others. */
	template<typename PrimitiveType>
	void PublishProxyData(TArrayView<PrimitiveType*> ScenePrimitives)
	{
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

	/** Gives the component the proxy its producer built, which the scene's add then takes rather than building one. */
	inline void SetBuiltSceneProxy(UPrimitiveComponent* ScenePrimitive, FPrimitiveSceneProxy* SceneProxy)
	{
		ScenePrimitive->AssignSceneProxy(SceneProxy);
	}

	/** Gives the scene desc and its scene data the proxy its producer built, which the scene's add then takes. */
	inline void SetBuiltSceneProxy(FPrimitiveSceneDesc* ScenePrimitive, FPrimitiveSceneProxy* SceneProxy)
	{
		ScenePrimitive->SceneProxy = SceneProxy;
		ScenePrimitive->GetSceneData().SceneProxy = SceneProxy;
	}

	/** The type a primitive is handled as: a component of any class as UPrimitiveComponent, a scene desc or scene data as itself. */
	template<typename PrimitiveType>
	using TPrimitiveBaseType = std::conditional_t<std::is_base_of_v<UPrimitiveComponent, PrimitiveType>, UPrimitiveComponent, PrimitiveType>;

	/** True for one primitive (a pointer), false for a TArray or TArrayView of them. */
	template<typename PrimitivesType>
	inline constexpr bool IsSinglePrimitive = std::is_pointer_v<std::decay_t<PrimitivesType>>;

	/** The primitive type of one primitive or of an array of them. */
	template<typename PrimitivesType, bool bIsSingle = IsSinglePrimitive<PrimitivesType>>
	struct TPrimitiveElementType
	{
		using Type = std::remove_pointer_t<std::decay_t<PrimitivesType>>;
	};
	template<typename PrimitivesType>
	struct TPrimitiveElementType<PrimitivesType, false>
	{
		using Type = std::remove_pointer_t<typename std::decay_t<PrimitivesType>::ElementType>;
	};

	/** One primitive or an array of them, seen as a view of base pointers (TPrimitiveBaseType): an array holds them already, one is held here.
	 *  An array holds UPrimitiveComponent*, FPrimitiveSceneDesc* or FPrimitiveSceneInfoData* exactly, as the scene's batches take them. */
	template<typename PrimitivesType>
	class TScenePrimitiveView
	{
	public:
		using FScenePrimitive = TPrimitiveBaseType<typename TPrimitiveElementType<PrimitivesType>::Type>;

		explicit TScenePrimitiveView(PrimitivesType& InPrimitives)
		{
			if constexpr (IsSinglePrimitive<PrimitivesType>)
			{
				SinglePrimitive = InPrimitives;
				ScenePrimitives = MakeArrayView(&SinglePrimitive, 1);
			}
			else
			{
				static_assert(std::is_same_v<typename std::decay_t<PrimitivesType>::ElementType, FScenePrimitive*>,
					"An array of primitives holds UPrimitiveComponent*, FPrimitiveSceneDesc* or FPrimitiveSceneInfoData* exactly");
				ScenePrimitives = TArrayView<FScenePrimitive*>(InPrimitives);
			}
		}

		TScenePrimitiveView(const TScenePrimitiveView&) = delete;
		TScenePrimitiveView& operator=(const TScenePrimitiveView&) = delete;

		/** The primitives, one or the array's */
		TArrayView<FScenePrimitive*> ScenePrimitives;

	private:
		/** The one primitive the view shows, when given one */
		FScenePrimitive* SinglePrimitive = nullptr;
	};

	/** Moves the component's entity and proxy out (it may build a new proxy at once), with the attachment counter its add incremented. Its
	 *  streaming registration and hit proxies go now, on the game thread. */
	ENGINE_API FPrimitiveProxyRelease MakeProxyRelease(UPrimitiveComponent& ScenePrimitive);

	/** Moves the scene desc's entity and proxy out of the desc and its scene data, as the component's (see the UPrimitiveComponent overload). */
	ENGINE_API FPrimitiveProxyRelease MakeProxyRelease(FPrimitiveSceneDesc& SceneDesc);

	/** Moves the entity and proxy out of scene data no component or desc holds the proxy beside, as the component's. */
	ENGINE_API FPrimitiveProxyRelease MakeProxyRelease(FPrimitiveSceneInfoData& SceneData);

	/** Removes the releases' proxies in one batch, from the scene they were added to, and releases their entities in the same write scope. */
	ENGINE_API void ReleaseProxyData(TArrayView<FPrimitiveProxyRelease> ProxyReleases);
}

	/*
	 * The helpers below can be called off the game thread (FastGeo's async render state jobs, the concurrent end-of-frame render state tasks),
	 * never from the render thread: a release from there would land in a tick the game thread has yet to close, after its remove command ran.
	 * Each writes the entities, and enqueues the render command paired with them, in one write scope, so the game producer never seals in
	 * between and the renderer always runs the command before it consumes the writes. Each opens an FStreamWriteScope: the creates on the
	 * world's game producer, as there is no entity yet; the releases and updates from the entity's stream. On the game thread it opens nothing.
	 */

	/**
	 * Adds primitives to the scene, which builds or takes each one's proxy, with each entity created first in the same tick (the scene's
	 * proxy build can write it). ScenePrimitives is a UPrimitiveComponent* or FPrimitiveSceneDesc*, or a TArray / TArrayView of either. A desc
	 * holds the proxy its producer built beforehand, or has the scene build one through its component interface; its producer sets its
	 * SourceTypeId to GetSourceTypeId<ProducerType>(), or leaves it 0 for its UObject's class. One primitive under a bulk reregister is added
	 * with its batch, and a batch is added whatever the flag (it is how the bulk reregister adds them). Returns the proxy of one primitive,
	 * null when none was built, and nothing for a batch. Pairs with ReleaseSceneProxy.
	 */
	template<typename PrimitivesType>
	auto CreateSceneProxy(const FGameProxyBuilder ProxyBuilder, PrimitivesType&& ScenePrimitives)
	{
		Private::TScenePrimitiveView<std::remove_reference_t<PrimitivesType>> PrimitiveView(ScenePrimitives);
		using PrimitiveType = typename decltype(PrimitiveView)::FScenePrimitive;
		static_assert(std::is_same_v<PrimitiveType, UPrimitiveComponent> || std::is_same_v<PrimitiveType, FPrimitiveSceneDesc>,
			"The scene adds components and scene descs: scene data alone has no transform, bounds or mobility");

		// The scene takes no empty batch
		if (!PrimitiveView.ScenePrimitives.IsEmpty() && !(Private::IsSinglePrimitive<PrimitivesType> && PrimitiveView.ScenePrimitives[0]->bBulkReregister))
		{
			FStreamWriteScope WriteScope(ProxyBuilder.GameProducer);
			FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
			Private::CreateEntityData(ProxyBuilder, PrimitiveView.ScenePrimitives);
			ProxyBuilder.ProxyScene->BatchAddPrimitives(PrimitiveView.ScenePrimitives);
			Private::PublishProxyData(PrimitiveView.ScenePrimitives);
		}
		if constexpr (Private::IsSinglePrimitive<PrimitivesType>)
		{
			return PrimitiveView.ScenePrimitives[0]->GetSceneProxy();
		}
	}

	/**
	 * For proxies their producer builds: creates each primitive's entity, runs BuildFunc(Primitive), which builds its proxy and may write the
	 * entity (an instance data flush), then adds the primitives with their proxies, all in one tick. ScenePrimitives as for the other
	 * CreateSceneProxy; BuildFunc gets each one as a UPrimitiveComponent* or FPrimitiveSceneDesc*. A primitive without an entity (no state
	 * stream on the world) is not built, and a build returning no proxy releases its entity. Returns the proxy of one primitive, null when
	 * none was built, and nothing for a batch. Pairs with ReleaseSceneProxy.
	 */
	template<typename PrimitivesType, typename BuildFunction>
	auto CreateSceneProxy(const FGameProxyBuilder ProxyBuilder, PrimitivesType&& ScenePrimitives, BuildFunction&& BuildFunc)
	{
		Private::TScenePrimitiveView<std::remove_reference_t<PrimitivesType>> PrimitiveView(ScenePrimitives);
		using PrimitiveType = typename decltype(PrimitiveView)::FScenePrimitive;
		static_assert(std::is_same_v<PrimitiveType, UPrimitiveComponent> || std::is_same_v<PrimitiveType, FPrimitiveSceneDesc>,
			"The scene adds components and scene descs: scene data alone has no transform, bounds or mobility");

		FStreamWriteScope WriteScope(ProxyBuilder.GameProducer);
		FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
		Private::CreateEntityData(ProxyBuilder, PrimitiveView.ScenePrimitives);

		TArray<PrimitiveType*, TInlineAllocator<1>> BuiltPrimitives;
		FPrimitiveSceneProxy* SingleProxy = nullptr;
		for (PrimitiveType* ScenePrimitive : PrimitiveView.ScenePrimitives)
		{
			TStateStreamHandle<FEntity>& StateStreamHandle = ScenePrimitive->GetSceneData().GetStateStreamHandle();
			if (!StateStreamHandle.IsHandleValid())
			{
				continue;
			}
			FPrimitiveSceneProxy* SceneProxy = BuildFunc(ScenePrimitive);
			if (!SceneProxy)
			{
				StateStreamHandle.ReleaseEntityData();
				continue;
			}
			Private::SetBuiltSceneProxy(ScenePrimitive, SceneProxy);
			BuiltPrimitives.Add(ScenePrimitive);
			SingleProxy = SceneProxy;
		}

		// Nothing to add when no proxy was built (no state stream, a build that failed or waits on its PSOs): the scene takes no empty batch
		if (!BuiltPrimitives.IsEmpty() && !(Private::IsSinglePrimitive<PrimitivesType> && PrimitiveView.ScenePrimitives[0]->bBulkReregister))
		{
			ProxyBuilder.ProxyScene->BatchAddPrimitives(MakeArrayView(BuiltPrimitives));
			Private::PublishProxyData(MakeArrayView(BuiltPrimitives));
		}
		if constexpr (Private::IsSinglePrimitive<PrimitivesType>)
		{
			return SingleProxy;
		}
	}

	/**
	 * Moves the primitive's entity, its proxy and the attachment counter its add incremented into a release, to remove later with
	 * ReleaseSceneProxy: the primitive can build a new proxy at once. A component's or desc's streaming registration and the hit proxies go
	 * now, on the game thread. PrimitiveType is a UPrimitiveComponent (of any class), FPrimitiveSceneDesc or FPrimitiveSceneInfoData: batching
	 * producers (FMassDestroyRenderStateContext, FFastGeoDestroyRenderStateContext) make these from scene data and release them together.
	 */
	template<typename PrimitiveType>
	FPrimitiveProxyRelease MakeProxyRelease(PrimitiveType& ScenePrimitive)
	{
		return Private::MakeProxyRelease(static_cast<Private::TPrimitiveBaseType<PrimitiveType>&>(ScenePrimitive));
	}

	/**
	 * Removes primitives from the scene they were added to: the scene destroys their resources, decrements their attachment counters, then
	 * deletes them at its next update; their entities are released in the same write scope. ScenePrimitives is a UPrimitiveComponent*,
	 * FPrimitiveSceneDesc* or FPrimitiveSceneInfoData*, a TArray / TArrayView of any of them, or a TArray / TArrayView of FPrimitiveProxyRelease
	 * made earlier (MakeProxyRelease), whose owners keep their scene data alive until the scene's remove command ran (a render command enqueued
	 * here). One component or desc under a bulk reregister is removed with its batch.
	 */
	template<typename PrimitivesType>
	void ReleaseSceneProxy(PrimitivesType&& ScenePrimitives)
	{
		if constexpr (std::is_convertible_v<std::remove_reference_t<PrimitivesType>&, TArrayView<FPrimitiveProxyRelease>>)
		{
			Private::ReleaseProxyData(ScenePrimitives);
		}
		else
		{
			Private::TScenePrimitiveView<std::remove_reference_t<PrimitivesType>> PrimitiveView(ScenePrimitives);
			using PrimitiveType = typename decltype(PrimitiveView)::FScenePrimitive;
			if constexpr (Private::IsSinglePrimitive<PrimitivesType> && !std::is_same_v<PrimitiveType, FPrimitiveSceneInfoData>)
			{
				if (PrimitiveView.ScenePrimitives[0]->bBulkReregister)
				{
					return;
				}
			}

			TArray<FPrimitiveProxyRelease, TInlineAllocator<1>> ProxyReleases;
			ProxyReleases.Reserve(PrimitiveView.ScenePrimitives.Num());
			for (PrimitiveType* ScenePrimitive : PrimitiveView.ScenePrimitives)
			{
				ProxyReleases.Add(Private::MakeProxyRelease(*ScenePrimitive));
			}
			Private::ReleaseProxyData(ProxyReleases);
		}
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
			CreateSceneProxy(PrimitiveScene.GetWorld(), ScenePrimitive);
			return;
		}

		FStreamWriteScope WriteScope(FindPrimitiveStream(ScenePrimitive->GetSceneData()));
		if (ScenePrimitive->ShouldRecreateProxyOnUpdateTransform())
		{
			// The Release/Create sequence rebuilds the proxy through the component interface, with a new entity.
			check(ScenePrimitive->GetPrimitiveComponentInterface());
			ReleaseSceneProxy(ScenePrimitive);
			CreateSceneProxy(PrimitiveScene.GetWorld(), ScenePrimitive);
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
			CreateSceneProxy(PrimitiveScene.GetWorld(), ScenePrimitive);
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
