// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightComponentId.h"
#include "LightSceneProxy.h"
#include "StateStream/StateStreamGameInterface.h"
#include "StateStream/StateStreamSceneProxyUtils.h"
#include "StateStream/LightStateStream.h"

namespace UE::StateStream::Light
{
	/** The transform component of a light at LightTransform. Rigid: the light math needs unit axes, and the radius carries the size.
	 *  LightPosition is the light's world position (w=1), or a directional light's direction (w=0). */
	inline FTransformComponent MakeTransformComponent(const FTransform& LightTransform, const FVector4& LightPosition)
	{
		FTransformComponent TransformComponent;
		TransformComponent.LightToWorld = LightTransform.ToMatrixNoScale();
		TransformComponent.Position = LightPosition;
		return TransformComponent;
	}

	/** What a light's entity is created with, as FPrimitiveSceneDesc is for a primitive. EntityType is FEntity, or FInvisibleEntity for an
	 *  editor invisible stationary light. */
	template<typename EntityType>
	struct TSceneDesc
	{
		/** The handle the entity is created in, beside the proxy pointer the producer keeps */
		TStateStreamHandle<EntityType>* EntityHandle = nullptr;

		/** The light's stable id, which the entity holds */
		FLightComponentId ComponentId;

		/** The transform the renderer adds the light with, as no proxy constructor takes one (MakeTransformComponent) */
		FTransformComponent LightTransform;

		/** GetClassTypeId(GetClass()) for a light component, GetSourceTypeId<ProducerType>() for the other producers */
		int32 SourceTypeId = 0;

		/** The mobility the proxy is built with (see GetEntityMobility) */
		EComponentMobility::Type ComponentMobility = EComponentMobility::Static;
	};

	/**
	 * Creates the light's entity, builds its proxy and gives the proxy to the entity with its transform: the renderer adds the light when
	 * it consumes the entity. Returns the proxy, null without an entity (no producer, no renderer scene, no consumer), and then BuildFunc
	 * is not called: a producer handing over a proxy it built beforehand (FastGeo) deletes it itself. Off the game thread (FastGeo's async
	 * render state jobs) it opens the write scope itself, as the primitive helpers do.
	 */
	template<typename EntityType, typename CreateFunction>
	FLightSceneProxy* CreateSceneProxy(const FGameProxyBuilder ProxyBuilder, const TSceneDesc<EntityType>& SceneDesc, CreateFunction&& BuildFunc)
	{
		// One tick holds the creation and the transform.
		FStreamWriteScope WriteScope(ProxyBuilder.GameProducer);
		FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
		TStateStreamHandle<EntityType>& EntityHandle = *SceneDesc.EntityHandle;
		FLightSceneProxy* SceneProxy = BuildSceneProxy<FProxyComponent>(ProxyBuilder, EntityHandle, EntityType{ .LightComponentId = SceneDesc.ComponentId },
			Forward<CreateFunction>(BuildFunc), SceneDesc.SourceTypeId, GetEntityMobility(SceneDesc.ComponentMobility));
		if (!SceneProxy)
		{
			return nullptr;
		}

		EntityHandle.SetComponentData(CopyTemp(SceneDesc.LightTransform));
		if constexpr (std::is_same_v<EntityType, FEntity>)
		{
			// Counted as it registers, as the scene's light add did: the renderer adds it at a later scene update. An FScene atomic.
			AutoRTFM::OnCommit([Scene = ProxyBuilder.ProxyScene]() { Scene->AdjustVisibleLights(1); });
		}
		return SceneProxy;
	}

	/**
	 * Releases the light's entity and clears SceneProxy: the renderer removes the light and deletes its proxy when it consumes the deletion.
	 * Off the game thread (FastGeo's async render state jobs) it opens the write scope itself, as the primitive helpers do.
	 */
	template<typename EntityType>
	void ReleaseSceneProxy(TStateStreamHandle<EntityType>& StateStreamHandle, FLightSceneProxy*& SceneProxy)
	{
		FStreamWriteScope WriteScope(StateStreamHandle.GetStateStream());
		if constexpr (std::is_same_v<EntityType, FEntity>)
		{
			// The scene CreateSceneProxy counted it in: the world's scene may have been replaced since (PIE's purge of the editor scene).
			if (FSceneInterface* Scene = SceneProxy ? SceneProxy->GetSceneInterface() : nullptr)
			{
				AutoRTFM::OnCommit([Scene]() { Scene->AdjustVisibleLights(-1); });
			}
		}
		StateStreamHandle.ReleaseEntityData();
		SceneProxy = nullptr;
	}
}
