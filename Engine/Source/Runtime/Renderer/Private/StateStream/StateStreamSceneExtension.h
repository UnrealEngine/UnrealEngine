// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "EntityStateStream.h"
#include "SceneExtensions.h"
#include "StateStreamManager.h"
#include "StateStreamTypeId.h"
#include "RenderStateStreamConsumer.h"
#include "StateStream/StateStreamGameInterface.h"

/** State stream scene extension to manage the scene updates */
class FStateStreamSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FStateStreamSceneExtension);

public:
	explicit FStateStreamSceneExtension(FScene& InScene);
	static bool ShouldCreateExtension(FScene& Scene);

	/** Open the consumer frame at the newest published tick, or the render loop's sub-frame time. Must
	 *  run BEFORE any consumer code (RemoveSceneLights, AllocateSceneLights, primitive equivalents) that
	 *  iterates ForeachDeletedEntities/ForeachCreatedEntities, so the (LastTickIndex, InterpolatedTick]
	 *  window contains all destroys/creates the consumers need to observe this frame. */
	void InterpolateStateStreamData() const;

	/** Close the consumer frame, retiring ticks older than the interpolated one. Must run AFTER all
	 *  consumer code in this scene update has observed the (LastTickIndex, InterpolatedTick]
	 *  window. Retiring earlier would drop destroyed entities before consumers iterate them,
	 *  leaking scene state (FLightSceneInfo etc.) until next add. */
	void GarbageCollectStateStreamData() const;

	//~ Begin ISceneExtension interface
	virtual void InitExtension(FScene& InScene) override;
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension interface

	TSharedPtr<UE::StateStream::FStateStreamManager, ESPMode::ThreadSafe> GetStreamManager() const
	{
		return StateStreamManager;
	}

	/** Consumer reading the streams this scene subscribed to, or null if the scene never resolved a manager.
	 *  This is what every state stream query goes through, and it owns the entity <-> scene data binding. */
	UE::StateStream::FRenderStateStreamConsumer* GetStateStreamConsumer() const
	{
		return StateStreamConsumer.Get();
	}

	/** Subscribe this scene to streams, for any scene extension reading them. Call on the game thread from
	 *  InitExtension: the consumer exists before any InitExtension runs, and reads the streams from the next
	 *  render frame. Does nothing for a scene without a manager. EntityTypeIds: the entity types of entity streams,
	 *  whose render data bindings the subscription makes room for before any of their entities binds. */
	RENDERER_API void AddStateStreams(TConstArrayView<uint32> StreamIds, TConstArrayView<int32> EntityTypeIds = {});

	void AddStateStream(uint32 StreamId)
	{
		AddStateStreams({StreamId});
	}

	void AddStateStream(UE::StateStream::IStateStream* StateStream)
	{
		check(StateStream);
		AddStateStreams({StateStream->GetStreamId()});
	}

	template<typename... EntityTypes>
	void AddStateStreams()
	{
		AddStateStreams({UE::StateStream::TEntityStateStream<EntityTypes>::Id...}, {UE::StateStream::GetEntityTypeId<EntityTypes>()...});
	}

private:
	class FUpdater : public ISceneExtensionUpdater
	{
		DECLARE_SCENE_EXTENSION_UPDATER(FUpdater, FStateStreamSceneExtension);

	public:
		explicit FUpdater(FStateStreamSceneExtension& InStateStreamSceneExtension)
			: StateStreamSceneExtension(InStateStreamSceneExtension)
		{
		}

		//~ Begin ISceneExtensionUpdater interface
		virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override;
		virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override
		{
		}
		//~ End ISceneExtensionUpdater interface

	private:
		FStateStreamSceneExtension& StateStreamSceneExtension;
	};

	class FRenderer : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FStateStreamSceneExtension);

	public:
		FRenderer(FSceneRendererBase& InSceneRenderer, FStateStreamSceneExtension& InSceneExtension)
			: ISceneExtensionRenderer(InSceneRenderer)
			, StateStreamSceneExtension(InSceneExtension)
		{
		}

	private:
		FStateStreamSceneExtension& StateStreamSceneExtension;
	};

	/** Shared state stream manager in between world/scene */
	TSharedPtr<UE::StateStream::FStateStreamManager, ESPMode::ThreadSafe> StateStreamManager = nullptr;

	/** Reads the streams this scene renders. Declared after StateStreamManager so it is destroyed first,
	 *  while the manager it unsubscribes from is still alive. */
	TUniquePtr<UE::StateStream::FRenderStateStreamConsumer> StateStreamConsumer;
};
