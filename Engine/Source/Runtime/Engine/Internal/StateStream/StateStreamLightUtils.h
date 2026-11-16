// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LightComponentId.h"
#include "LightSceneProxy.h"
#include "StateStream/StateStreamGameInterface.h"
#include "StateStream/StateStreamSceneProxyUtils.h"
#include "StateStream/LightStateStream.h"

class ULightComponent;

namespace UE::StateStream::Light
{
	/**
	 * Creates the light's entity, builds its proxy and gives the proxy to the entity: the renderer adds the light when it consumes the entity.
	 * EntityType is FEntity, or FInvisibleEntity for an editor invisible stationary light.
	 * Without an entity (no renderer scene, no state stream) the proxy is deleted and SceneProxy left null.
	 */
	template<typename EntityType, typename CreateFunction>
	FLightSceneProxy* CreateSceneProxy(UWorld* World, TStateStreamHandle<EntityType>& StateStreamHandle, FLightSceneProxy*& SceneProxy,
		const FLightComponentId LightComponentId, CreateFunction&& BuildFunc, const int32 SourceTypeId = GetSourceTypeId<::ULightComponent>())
	{
		UE::StateStream::Private::CreateEntitySceneProxy<FProxyComponent>(World, StateStreamHandle, SceneProxy,
			EntityType{ .LightComponentId = LightComponentId }, Forward<CreateFunction>(BuildFunc), SourceTypeId);
		if constexpr (std::is_same_v<EntityType, FEntity>)
		{
			// Counted as it registers, as the scene's light add did: the renderer adds it at a later scene update.
			if (FSceneInterface* Scene = SceneProxy ? SceneProxy->GetSceneInterface() : nullptr)
			{
				AutoRTFM::OnCommit([Scene]() { Scene->AdjustVisibleLights(1); });
			}
		}
		return SceneProxy;
	}

	/** Runs ReleaseFunc, then releases the light's entity: the renderer removes the light and deletes its proxy when it consumes the deletion. */
	template<typename EntityType, typename ReleaseFunction>
	void ReleaseSceneProxy(TStateStreamHandle<EntityType>& StateStreamHandle, FLightSceneProxy*& SceneProxy, ReleaseFunction&& ReleaseFunc)
	{
		if constexpr (std::is_same_v<EntityType, FEntity>)
		{
			// The proxy's scene is the one CreateSceneProxy counted it in.
			if (FSceneInterface* Scene = SceneProxy ? SceneProxy->GetSceneInterface() : nullptr)
			{
				AutoRTFM::OnCommit([Scene]() { Scene->AdjustVisibleLights(-1); });
			}
		}
		UE::StateStream::Private::ReleaseEntitySceneProxy(StateStreamHandle, SceneProxy, Forward<ReleaseFunction>(ReleaseFunc));
	}

	/**
	 * Writes one component of the light's entity. From closed (AutoRTFM) code the write runs at commit, after the create
	 * it follows, as the light render commands did: an aborted change never reaches the renderer. ModifyFunc runs later
	 * there, so it must not reference locals.
	 */
	template<typename EntityType, typename ModifyFunction>
	void ModifyComponentData(const TStateStreamHandle<EntityType>& StateStreamHandle, ModifyFunction&& ModifyFunc)
	{
		AutoRTFM::OnCommit([&StateStreamHandle, ModifyFunc = Forward<ModifyFunction>(ModifyFunc)]() mutable
		{
			StateStreamHandle.ModifyComponentData(MoveTemp(ModifyFunc));
		});
	}
}
