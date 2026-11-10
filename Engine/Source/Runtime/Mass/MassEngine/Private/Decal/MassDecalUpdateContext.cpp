// Copyright Epic Games, Inc. All Rights Reserved.

#include "Decal/MassDecalUpdateContext.h"

#include "CoreGlobals.h"
#include "RenderingThread.h"
#include "SceneInterface.h"

namespace UE::MassEngine::Decal::Private
{
	/**
	 * BatchUpdateDecals resets path-traced accumulation for an add or a removal, not for an in-place update.
	 * Queued behind the batch, so the reset happens once the render thread has applied it.
	 */
	static void InvalidatePathTracedOutputAfterBatch(FSceneInterface* Scene)
	{
		ENQUEUE_RENDER_COMMAND(FMassDecalInvalidatePathTracedOutput)(
			[Scene](FRHICommandListBase&)
			{
				Scene->InvalidatePathTracedOutput();
			});
	}
}

FMassDecalUpdateContext::FMassDecalUpdateContext(const TNotNull<FSceneInterface*> InScene)
	: Scene(InScene)
{
}

FMassDecalUpdateContext::~FMassDecalUpdateContext()
{
	check(IsInGameThread());
	Process();
}

void FMassDecalUpdateContext::Process()
{
	if (!Updates.IsEmpty())
	{
		// BatchUpdateDecals takes the array and forwards it to the render thread.
		Scene->BatchUpdateDecals(MoveTemp(Updates));
		Updates.Reset();
		UE::MassEngine::Decal::Private::InvalidatePathTracedOutputAfterBatch(Scene);
	}
}

void FMassDecalUpdateContext::UpdateDecal(FMassDecalUpdateContext* InContext, const FDeferredDecalUpdateParams& InParams, FSceneInterface* InScene)
{
	check(InScene);
	check(InParams.DecalProxy);

	if (InContext)
	{
		checkf(InScene == InContext->Scene, TEXT("Expecting the scene to match the context one"));
		InContext->Updates.Add(InParams);
	}
	else
	{
		InScene->BatchUpdateDecals(TArray<FDeferredDecalUpdateParams>{ InParams });
		UE::MassEngine::Decal::Private::InvalidatePathTracedOutputAfterBatch(InScene);
	}
}
