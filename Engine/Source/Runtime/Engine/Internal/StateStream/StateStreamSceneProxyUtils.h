// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "Engine/World.h"
#include "EntityStateStream.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamGameInterface.h"

// The proxy lifetime shared by the scene proxy producers. Call it through the typed wrappers (UE::StateStream::Light).
namespace UE::StateStream::Private
{
	/** Builds the proxy, then creates the entity on the world's game lane and gives it the proxy: the renderer only adds
	 *  what it sees created with a proxy component, so a build that returns no proxy creates no entity.
	 *  From closed (AutoRTFM) code the entity is created at commit, as the light render commands were sent: the stream's
	 *  locks are not transactional, and an aborted registration must not reach the renderer. The rollback frees the proxy. */
	template<typename ProxyComponentType, typename EntityType, typename ProxyType, typename CreateFunction>
	ProxyType* CreateEntitySceneProxy(UWorld* World, TStateStreamHandle<EntityType>& StateStreamHandle, ProxyType*& SceneProxy,
		EntityType EntityData, CreateFunction&& BuildFunc, const int32 SourceTypeId)
	{
		if (!World)
		{
			return nullptr;
		}

		// A null scene (FNullScene: PIE's purged editor scene, -nullrhi) has no renderer to consume the entity, but the
		// stream can outlive the scene that subscribed to it, so an entity created here would never be read nor freed.
		FStateStreamProducer* Producer = World->Scene && World->Scene->GetRenderScene() ? GetGameProducer(World) : nullptr;

		SceneProxy = BuildFunc();
		if (SceneProxy && !Producer)
		{
			// No entity (no renderer scene, or no state stream subsystem on servers and commandlets): nothing would
			// ever add the proxy to a scene or delete it.
			delete SceneProxy;
			SceneProxy = nullptr;
		}
		else if (SceneProxy)
		{
			// The handle is a member of the proxy's owner, which a transaction can only free at a later GC.
			AutoRTFM::OnCommit([&StateStreamHandle, Producer, EntityData = MoveTemp(EntityData), SourceTypeId, NewSceneProxy = SceneProxy]() mutable
			{
				Producer->CreateEntityData(StateStreamHandle, MoveTemp(EntityData), SourceTypeId);
				StateStreamHandle.ModifyComponentData([NewSceneProxy](ProxyComponentType& ComponentData)
				{
					ComponentData.SceneProxy = NewSceneProxy;
				});
			});
		}
		return SceneProxy;
	}

	/** Runs ReleaseFunc, then releases the entity: the renderer removes the proxy and deletes it when it consumes the deletion.
	 *  From closed (AutoRTFM) code the entity is released at commit, so an aborted unregistration keeps the light. */
	template<typename EntityType, typename ProxyType, typename ReleaseFunction>
	void ReleaseEntitySceneProxy(TStateStreamHandle<EntityType>& StateStreamHandle, ProxyType*& SceneProxy, ReleaseFunction&& ReleaseFunc)
	{
		ReleaseFunc();
		AutoRTFM::OnCommit([&StateStreamHandle]()
		{
			StateStreamHandle.ReleaseEntityData();
		});
		SceneProxy = nullptr;
	}
}
