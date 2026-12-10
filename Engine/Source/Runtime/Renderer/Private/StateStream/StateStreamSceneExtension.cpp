// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateStreamSceneExtension.h"
#include "ScenePrivate.h"
#include "RenderingThread.h"
#include "StateStream/StateStreamSubsystem.h"

IMPLEMENT_SCENE_EXTENSION(FStateStreamSceneExtension);

FStateStreamSceneExtension::FStateStreamSceneExtension(FScene& InScene) : ISceneExtension(InScene)
{
	// Here rather than in InitExtension, so other extensions can subscribe from theirs whatever order they init in.
	if (UWorld* World = InScene.GetWorld())
	{
		if (UStateStreamSubsystem* Subsystem = World->GetSubsystem<UStateStreamSubsystem>())
		{
			StateStreamManager = Subsystem->GetStreamManager();
		}
	}

	if (StateStreamManager)
	{
		StateStreamConsumer = MakeUnique<UE::StateStream::FRenderStateStreamConsumer>(StateStreamManager);
	}
}

bool FStateStreamSceneExtension::ShouldCreateExtension(FScene& Scene)
{
	// A scene consumes the stream exactly when its world produces it: the world has a subsystem whenever the process can
	// render and supports its world type, so a recreated scene still pairs with the world's producer.
	UWorld* World = Scene.GetWorld();
	return World && World->GetSubsystem<UStateStreamSubsystem>();
}

ISceneExtensionRenderer* FStateStreamSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	return new FRenderer(InSceneRenderer, *this);
}

void FStateStreamSceneExtension::InitExtension(FScene& InScene)
{
	// No stream is subscribed here: each reader subscribes its own through AddStateStreams.
	if (!StateStreamConsumer)
	{
		// Only expected once the world's subsystem has released its manager in Deinitialize: such a scene gets no primitive
		// (see FPrimitiveSceneExtension).
		UE_LOGF(LogStateStream, Log,
			"[Scene=%p]-No state stream manager at scene extension init; this scene will not consume state streams",
			&InScene);
	}
}

void FStateStreamSceneExtension::AddStateStreams(TConstArrayView<uint32> StreamIds, TConstArrayView<int32> EntityTypeIds)
{
	if (!StateStreamConsumer)
	{
		return;
	}

	// Reserved here, on the game thread, so ticks closed before the claim runs are queued behind it
	// rather than delivered ahead of the render commands already in flight.
	StateStreamConsumer->ReserveStateStreams(StreamIds);

	// Claimed on the render thread: a recreated scene's predecessor releases its streams there, when it is deleted.
	// The scene is deleted through the same queue, so the consumer outlives this command. A command of its own, never inside a scene
	// update, so the render data bindings grow while no scene extension task reads them.
	ENQUEUE_RENDER_COMMAND(ClaimStateStreams)(
		[Consumer = StateStreamConsumer.Get(), ClaimedIds = TArray<uint32>(StreamIds), EntityTypes = TArray<int32>(EntityTypeIds), ScenePtr = &Scene](FRHICommandListImmediate&)
		{
			Consumer->AddStateStreams(ClaimedIds);
			Consumer->AddRenderEntityTypes(EntityTypes);

			if (UE::StateStream::CanDebugStateStream())
			{
				UE_LOGF(LogStateStream, Log, "[Scene=%p]-State stream consumer subscribed to %d streams", ScenePtr, ClaimedIds.Num());
			}
		});
}

ISceneExtensionUpdater* FStateStreamSceneExtension::CreateUpdater()
{
	return new FUpdater(*this);
}

void FStateStreamSceneExtension::InterpolateStateStreamData() const
{
	if (StateStreamConsumer)
	{
		// The target is the newest published tick, or the render loop's sub-frame, never the view family's time:
		// preview viewports, locked views and captures can render with times no tick was stamped at.
		StateStreamConsumer->BeginConsumerFrame();
	}
}

void FStateStreamSceneExtension::GarbageCollectStateStreamData() const
{
	if (StateStreamConsumer)
	{
		StateStreamConsumer->EndConsumerFrame();
	}
}

void FStateStreamSceneExtension::FUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	if (StateStreamSceneExtension.StateStreamConsumer)
	{
		StateStreamSceneExtension.StateStreamConsumer->ExecuteRegisteredSystems();
	}
}
