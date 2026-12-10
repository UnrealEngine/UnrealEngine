// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * The setup every scene type on the state stream follows (lights, primitives, sky light, fog, sky atmosphere, annotations):
 * - Entity: UE::StateStream::<Type>::FEntity holds only the type's stable component id. A proxy the game builds is in
 *   <Type>::FProxyComponent, set once when the entity is created: a new proxy gets a new entity.
 * - Handle: DECLARE_STATE_STREAM_HANDLE(<Type>::FEntity) beside the pointer to the proxy it goes with.
 * - Creation, entity first, in one tick: FStateStreamProducer::CreateEntityData on the producer of an FGameProxyBuilder (the world's),
 *   then the build (it may write the entity), then the proxy component: the renderer adds what it sees created with a proxy component.
 *   BuildSceneProxy does all three; a build returning no proxy releases the entity. The typed helpers in StateStream<Type>Utils.h do
 *   the same around their scene's functions (a primitive's scene info only the renderer can build). No entity without a renderer scene
 *   and a subscribed consumer. Source type from
 *   GetClassTypeId(GetClass()) for a UObject producer, GetSourceTypeId<ProducerType>() for the others; mobility from GetEntityMobility:
 *   entities of one class and mobility share their value pages.
 * - Release: ReleaseEntityData on the handle, or the typed helper paired with the creation (<Type>::ReleaseSceneProxy);
 *   batching primitive producers move the proxy and its entity out of the scene data at once and remove them later,
 *   in one batch. The renderer removes the proxy from the deleted walk. A primitive's remove
 *   command, which destroys its resources, runs ahead of the scene update consuming the release: both are made in one write scope, and
 *   ENQUEUE_SCENE_UPDATE seals and enqueues under the producer's tick lock.
 * - Writes: producers write the handle directly, on a producer thread. A write with logic of its own that more than one producer
 *   makes gets one helper in StateStream<Type>Utils.h. SetComponentData for a small component written whole, OverwriteComponentData
 *   to fill a value in place, ModifyComponentData only when the write reads the previous value.
 * - Off the game thread (FastGeo's async render state jobs, the concurrent end-of-frame render state tasks), never from the render thread
 *   (the runtime landscape releases its primitives from the game thread, after the render commands using them): the helpers open the write
 *   scope themselves around the entity write and the render command paired with it, so the game producer never seals in between. A
 *   creation opens it on the world's game producer, any later write from the entity's stream (FStreamWriteScope both). A write outside
 *   the helpers opens one only on a thread nothing scopes: the game thread, its parallel tasks and the end-of-frame workers need none.
 * - Renderer: one F<Type>SceneExtension, the only reader of the type's consumer, with one UpdateScene<Type>s step in FScene::Update
 *   (removed, allocated and bound, added); other extensions use its walks.
 */
namespace UE::StateStream
{
	/** The source type of a UObject producer's entities, from its class (GetClass()): the nearest native class, so a Blueprint subclass
	 *  shares its parent's value pages. Cached per class. A producer that is not a UObject takes GetSourceTypeId<ProducerType>(). */
	inline int32 GetClassTypeId(const UClass* ObjectClass)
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

	/** The mobility of the entity of a component that has this mobility: a movable one is written most ticks. A mobility change
	 *  recreates the render state, hence the entity. */
	inline EEntityMobility GetEntityMobility(const EComponentMobility::Type ComponentMobility)
	{
		return ComponentMobility == EComponentMobility::Movable ? EEntityMobility::Dynamic : EEntityMobility::Static;
	}

	/** What a producer creates its entities and proxies with: its world's renderer scene and game producer. The create helpers take one, made
	 *  from the world (a producer passes its world), or, where the creation runs on a thread that may not look them up (FastGeo's async
	 *  render state jobs), from the two looked up beforehand on the game thread. */
	struct FGameProxyBuilder
	{
		/** The world's scene and game producer, looked up now (GetGameProducer): from the game thread or a parallel game thread task only,
		 *  as the lookup reads the world's subsystems. Implicit, so a producer passes its world to the create helpers. */
		FGameProxyBuilder(UWorld* World)
		:	ProxyScene(World ? World->Scene : nullptr)
		,	GameProducer(GetGameProducer(World))
		{
		}

		/** A scene and producer looked up beforehand on the game thread, for creations on a worker (FastGeo's async render state jobs) */
		FGameProxyBuilder(FSceneInterface* InProxyScene, FStateStreamProducer* InGameProducer)
		:	ProxyScene(InProxyScene)
		,	GameProducer(InGameProducer)
		{
		}

		/** The scene the proxies are added to */
		FSceneInterface* ProxyScene = nullptr;

		/** The producer the entities are created in: null without a state stream, and whenever ProxyScene is null */
		FStateStreamProducer* GameProducer = nullptr;
	};

	/**
	 * Creates the entity of a proxy the producer builds, builds the proxy, then gives the entity the proxy in ProxyComponentType, in one
	 * tick (entity first: the build can write the entity). Returns the proxy, null when no entity was created (no producer, no renderer
	 * scene, no consumer), and then BuildFunc is not called: a producer handing over a proxy it built beforehand deletes it itself. A
	 * build returning no proxy releases the entity. From closed (AutoRTFM) code an abort removes the entity and the rollback frees the
	 * proxy; the proxy component is written at commit.
	 */
	template<typename ProxyComponentType, typename EntityType, typename CreateFunction>
	decltype(ProxyComponentType::SceneProxy) BuildSceneProxy(const FGameProxyBuilder ProxyBuilder, TStateStreamHandle<EntityType>& StateStreamHandle,
		EntityType&& EntityData, CreateFunction&& BuildFunc, const int32 SourceTypeId, const EEntityMobility EntityMobility)
	{
		FEntityCreationScope CreationScope(ProxyBuilder.GameProducer);
		if (ProxyBuilder.GameProducer)
		{
			ProxyBuilder.GameProducer->CreateEntityData(StateStreamHandle, MoveTemp(EntityData), SourceTypeId, EntityMobility);
		}
		if (!StateStreamHandle.IsHandleValid())
		{
			return nullptr;
		}

		decltype(ProxyComponentType::SceneProxy) SceneProxy = BuildFunc();
		if (!SceneProxy)
		{
			StateStreamHandle.ReleaseEntityData();
			return nullptr;
		}

		StateStreamHandle.SetComponentData(ProxyComponentType{ .SceneProxy = SceneProxy });
		return SceneProxy;
	}
}

namespace UE::StateStream
{
	/** Increasing across all worlds: orders entities by registration, which reused entity indices cannot.
	 *  Not transactional: an aborted registration only leaves a gap. */
	ENGINE_API uint64 MakeEntitySerial();
}
