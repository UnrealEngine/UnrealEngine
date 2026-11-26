// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM.h"
#include "Engine/World.h"
#include "EntityStateStream.h"
#include "Hash/CityHash.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamGameInterface.h"
#include "UObject/Class.h"

/**
 * The setup every scene type on the state stream follows (lights, primitives), so a new type copies one pattern:
 * - Entity: UE::StateStream::<Type>::FEntity holds only the type's stable component id. The proxy is in <Type>::FProxyComponent,
 *   set once when the entity is created: a new proxy gets a new entity.
 * - Handle: DECLARE_STATE_STREAM_HANDLE(<Type>::FEntity) beside the pointer to the proxy it goes with.
 * - Creation: every producer calls <Type>::CreateSceneProxy, entity first: CreateSceneEntity creates the entity, the proxy is
 *   built (it may write the entity), then SetEntityProxy gives the entity its proxy, all in one tick: the renderer adds what it sees
 *   created with a proxy component. A build returning no proxy releases the entity. The primitives' scene add builds the scene info
 *   only the renderer can build. No entity without a renderer scene and a game producer. Source type from the producer's most derived native class
 *   (GetClassSourceTypeId, or GetSourceTypeId<ProducerClass>()), mobility from the proxy: entities of one class and mobility share
 *   their value pages.
 * - Release: with the proxy, through <Type>::ReleaseSceneProxy; batching primitive producers take the proxy and its entity out of the
 *   scene data (Primitive::TakeProxyRelease) and remove them later with Primitive::ReleaseSceneProxies. The renderer removes the proxy
 *   from the deleted walk. A primitive's remove command, which destroys its resources, runs ahead of the scene update consuming the
 *   release: both are made in one write scope, and ENQUEUE_SCENE_UPDATE seals and enqueues under the producer's tick lock. A release
 *   reaching no stream (after the world's stream subsystem deinitialized) is removed by its command (FPrimitiveSceneExtension::RemoveStreamlessPrimitive).
 * - Writes: producers write the handle directly, on a producer thread. A component more than one producer writes gets one helper in
 *   StateStream<Type>Utils.h, named after the scene function it replaces. OverwriteComponentData unless the write reads the
 *   previous value.
 * - Off the game thread (FastGeo's async render state jobs, the concurrent end-of-frame render state tasks), never from the render thread
 *   (the runtime landscape releases its primitives from the game thread, after the render commands using them): the helpers open the write
 *   scope themselves around the entity write and the render command paired with it, so the game producer never seals in between. A
 *   creation opens it on the world's game producer, any later write from the entity's stream (FStreamWriteScope both). A write outside
 *   the helpers opens one itself.
 * - Renderer: one F<Type>SceneExtension, the only reader of the type's consumer, with one UpdateScene<Type>s step in FScene::Update
 *   (removed, allocated and bound, added); other extensions use its walks.
 */
namespace UE::StateStream
{
	/** The game producer writing a scene's entities: null when the scene has no renderer (FNullScene: PIE's purged editor scene,
	 *  -nullrhi) or its world no state stream, as nothing would ever consume the entities. Producers build no proxy without one. */
	inline FStateStreamProducer* FindSceneProducer(FSceneInterface* ProxyScene)
	{
		if (!ProxyScene || !ProxyScene->GetRenderScene())
		{
			return nullptr;
		}

		UWorld* SceneWorld = ProxyScene->GetWorld();
		FStateStreamProducer* GameProducer = GetGameProducer(SceneWorld);

		// A rendered editor, game or PIE world always has the subsystem: without its producer, the world's proxies never reach the renderer.
		const EWorldType::Type WorldType = SceneWorld ? SceneWorld->WorldType.GetValue() : EWorldType::None;
		ensureMsgf(GameProducer || (WorldType != EWorldType::Editor && WorldType != EWorldType::Game && WorldType != EWorldType::PIE),
			TEXT("No state stream producer for the rendered world %s (type %d): its lights and primitives will not render."),
			*GetNameSafe(SceneWorld), static_cast<int32>(WorldType));
		return GameProducer;
	}

	/** The source type of a class's entities: its nearest native class, so a Blueprint subclass shares its parent's value pages. Cached per class. */
	inline int32 GetClassSourceTypeId(const UClass* ObjectClass)
	{
		const UClass* NativeClass = ObjectClass;
		while (NativeClass && !NativeClass->HasAnyClassFlags(CLASS_Native))
		{
			NativeClass = NativeClass->GetSuperClass();
		}
		if (!NativeClass)
		{
			return 0;
		}

		// Transactionally safe: scene graph meshes register inside AutoRTFM transactions.
		static FTransactionallySafeRWLock CacheLock;
		static TMap<const UClass*, int32> ClassSourceTypeIds;
		{
			UE::TReadScopeLock ReadLock(CacheLock);
			if (const int32* CachedId = ClassSourceTypeIds.Find(NativeClass))
			{
				return *CachedId;
			}
		}

		const FString ClassPath = NativeClass->GetPathName();
		int32 SourceTypeId = 0;
		// The type id registry takes a lock AutoRTFM can't roll back. The id is a function of the class path only: kept on an abort.
		AutoRTFM::Open([&SourceTypeId, &ClassPath]()
		{
			SourceTypeId = GetHashedSourceTypeId(CityHash64(reinterpret_cast<const char*>(*ClassPath), ClassPath.Len() * sizeof(TCHAR)));
		});
		UE::TWriteScopeLock WriteLock(CacheLock);
		ClassSourceTypeIds.Add(NativeClass, SourceTypeId);
		return SourceTypeId;
	}
}

// The entity and proxy lifetime shared by the scene producers. Call it through the typed wrappers (UE::StateStream::Light, UE::StateStream::Primitive).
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
	 *  entity, without a renderer scene. From closed (AutoRTFM) code the entity is created at commit. */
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

	/** Creates the entity of a proxy about to be built, on the game producer: the one way a scene type creates its entities. The build
	 *  may write it, and SetEntityProxy then gives it the proxy, in the same tick. From closed (AutoRTFM) code the entity is minted at
	 *  once and an abort removes it (see CreateEntityData). False when no entity was created (no consumer reads the stream): nothing
	 *  would bring the proxy to the renderer. */
	template<typename EntityType>
	bool CreateSceneEntity(FStateStreamProducer& GameProducer, TStateStreamHandle<EntityType>& StateStreamHandle, EntityType&& EntityData,
		const int32 SourceTypeId, const EEntityMobility EntityMobility)
	{
		GameProducer.CreateEntityData(StateStreamHandle, MoveTemp(EntityData), SourceTypeId, EntityMobility);
		return StateStreamHandle.IsHandleValid();
	}

	/** Gives the entity CreateSceneEntity created its built proxy, in the tick that created it: the renderer adds the proxy when it
	 *  consumes the creation, and deletes it with the entity, so a create and release in one transaction still carries it. A handle write
	 *  from closed (AutoRTFM) code is skipped once the transaction releases the handle, so from there the proxy is written by index at
	 *  commit, ahead of the release's removal: commit handlers run in order. */
	template<typename ProxyComponentType, typename EntityType, typename ProxyType>
	void SetEntityProxy(const TStateStreamHandle<EntityType>& StateStreamHandle, ProxyType* SceneProxy)
	{
		const auto WriteProxy = [SceneProxy](ProxyComponentType& ComponentData)
		{
			ComponentData.SceneProxy = SceneProxy;
		};
		if (AutoRTFM::IsClosed())
		{
			AutoRTFM::OnCommit([StateStream = StateStreamHandle.GetStateStream(), EntityIndex = static_cast<int32>(StateStreamHandle.GetEntityIndex()), WriteProxy]()
			{
				if (StateStream && !StateStream->IsHandleAccessDisabled())
				{
					FStateStreamProducer::OverwriteEntityComponent<ProxyComponentType>(*StateStream, EntityIndex, WriteProxy);
				}
			});
			return;
		}

		StateStreamHandle.OverwriteComponentData(WriteProxy);
	}

	/** Creates the entity on the world's game lane, builds the proxy, then gives the entity the proxy (entity first, see the pattern
	 *  above): the build can write the entity. A build that returns no proxy releases the entity. From closed (AutoRTFM) code an
	 *  abort removes the entity and the rollback frees the proxy; the proxy component is written at commit. */
	template<typename ProxyComponentType, typename EntityType, typename CreateFunction>
	decltype(ProxyComponentType::SceneProxy) CreateEntitySceneProxy(UWorld* World, TStateStreamHandle<EntityType>& StateStreamHandle,
		EntityType EntityData, CreateFunction&& BuildFunc, const int32 SourceTypeId)
	{
		if (!World)
		{
			return nullptr;
		}

		// The stream can outlive the scene that subscribed to it, so an entity created without a renderer would never be read nor freed.
		// No entity (no renderer scene, or no state stream subsystem on servers and commandlets): nothing would ever add a proxy to a
		// scene or delete it, so none is built.
		FStateStreamProducer* Producer = FindSceneProducer(World->Scene);
		if (!Producer)
		{
			// BuildFunc may hand over a proxy its producer built beforehand (FastGeo's async render state jobs): deleted, not leaked.
			delete BuildFunc();
			return nullptr;
		}

		// No consumer reads the stream: nothing would ever add the proxy to a scene or delete it, so none is kept.
		if (!CreateSceneEntity(*Producer, StateStreamHandle, MoveTemp(EntityData), SourceTypeId, EEntityMobility::Static))
		{
			delete BuildFunc();
			return nullptr;
		}

		decltype(ProxyComponentType::SceneProxy) SceneProxy = BuildFunc();
		if (!SceneProxy)
		{
			StateStreamHandle.ReleaseEntityData();
			return nullptr;
		}

		SetEntityProxy<ProxyComponentType>(StateStreamHandle, SceneProxy);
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
