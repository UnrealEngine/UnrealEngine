// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "Engine/World.h"
#include "EntityStateStream.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamGameInterface.h"

// The entity and proxy lifetime shared by the scene producers (lights call it through UE::StateStream::Light).
namespace UE::StateStream::Private
{
	/** Increasing across all worlds: orders entities by registration, which reused entity indices cannot.
	 *  Not transactional: an aborted registration only leaves a gap. */
	ENGINE_API uint64 MakeEntitySerial();

	/** The world's game producer when it has a renderer scene, else null.
	 *  A null scene (FNullScene: PIE's purged editor scene, -nullrhi) has no renderer to consume an entity, but the stream
	 *  can outlive the scene that subscribed to it, so an entity created there would never be read nor freed. */
	inline FStateStreamProducer* GetRenderSceneGameProducer(UWorld* World)
	{
		return World && World->Scene && World->Scene->GetRenderScene() ? GetGameProducer(World) : nullptr;
	}

	/** Creates the entity of a feature the renderer builds from its components, which the caller writes next. False, and no
	 *  entity, without a renderer scene. From closed (AutoRTFM) code the entity is created at commit, as in CreateEntitySceneProxy. */
	template<typename EntityType>
	bool CreateEntity(UWorld* World, TStateStreamHandle<EntityType>& StateStreamHandle, EntityType EntityData, const int32 SourceTypeId)
	{
		FStateStreamProducer* Producer = GetRenderSceneGameProducer(World);
		if (!Producer)
		{
			return false;
		}
		AutoRTFM::OnCommit([&StateStreamHandle, Producer, EntityData = MoveTemp(EntityData), SourceTypeId]() mutable
		{
			Producer->CreateEntityData(StateStreamHandle, MoveTemp(EntityData), SourceTypeId);
		});
		return true;
	}

	/** Builds the proxy, then creates the entity on the world's game lane and gives it the proxy: the renderer only adds
	 *  what it sees created with a proxy component, so a build that returns no proxy creates no entity.
	 *  From closed (AutoRTFM) code the entity is created at commit, as the light render commands were sent: the stream's
	 *  locks are not transactional, and an aborted registration must not reach the renderer. The rollback frees the proxy. */
	template<typename ProxyComponentType, typename EntityType, typename CreateFunction>
	decltype(ProxyComponentType::SceneProxy) CreateEntitySceneProxy(UWorld* World, TStateStreamHandle<EntityType>& StateStreamHandle,
		EntityType EntityData, CreateFunction&& BuildFunc, const int32 SourceTypeId)
	{
		if (!World)
		{
			return nullptr;
		}

		FStateStreamProducer* Producer = GetRenderSceneGameProducer(World);

		decltype(ProxyComponentType::SceneProxy) SceneProxy = BuildFunc();
		if (SceneProxy && !Producer)
		{
			// No entity (no renderer scene, or no state stream subsystem on servers and commandlets): nothing would
			// ever add the proxy to a scene or delete it.
			delete SceneProxy;
			return nullptr;
		}
		if (SceneProxy)
		{
			// The handle is a member of the proxy's owner, which a transaction can only free at a later GC.
			AutoRTFM::OnCommit([&StateStreamHandle, Producer, EntityData = MoveTemp(EntityData), SourceTypeId, SceneProxy]() mutable
			{
				Producer->CreateEntityData(StateStreamHandle, MoveTemp(EntityData), SourceTypeId);
				StateStreamHandle.ModifyComponentData([SceneProxy](ProxyComponentType& ComponentData)
				{
					ComponentData.SceneProxy = SceneProxy;
				});
			});
		}
		return SceneProxy;
	}

	/** Releases the entity: the renderer removes it, and deletes its proxy, when it consumes the deletion.
	 *  From closed (AutoRTFM) code the entity is released at commit, so an aborted unregistration keeps it. */
	template<typename EntityType>
	void ReleaseEntitySceneProxy(TStateStreamHandle<EntityType>& StateStreamHandle)
	{
		AutoRTFM::OnCommit([&StateStreamHandle]()
		{
			StateStreamHandle.ReleaseEntityData();
		});
	}

	/** Writes one component of the entity. From closed (AutoRTFM) code the write runs at commit, after the create it follows:
	 *  an aborted change never reaches the renderer. ModifyFunc runs later there, so it must not reference locals. */
	template<typename EntityType, typename ModifyFunction>
	void ModifyEntityComponentData(const TStateStreamHandle<EntityType>& StateStreamHandle, ModifyFunction&& ModifyFunc)
	{
		AutoRTFM::OnCommit([&StateStreamHandle, ModifyFunc = Forward<ModifyFunction>(ModifyFunc)]() mutable
		{
			StateStreamHandle.ModifyComponentData(MoveTemp(ModifyFunc));
		});
	}

	/** Replaces one component of the entity, without the copy of its previous value ModifyEntityComponentData starts from. Same commit rule. */
	template<typename EntityType, typename ComponentType>
	void SetEntityComponentData(const TStateStreamHandle<EntityType>& StateStreamHandle, ComponentType ComponentData)
	{
		AutoRTFM::OnCommit([&StateStreamHandle, ComponentData = MoveTemp(ComponentData)]() mutable
		{
			StateStreamHandle.SetComponentData(MoveTemp(ComponentData));
		});
	}
}
