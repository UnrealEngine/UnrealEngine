// Copyright Epic Games, Inc. All Rights Reserved.

#include "Decal/MassDecalUpdateContext.h"

#include "CoreGlobals.h"
#include "Decals/DecalBatching.h"
#include "SceneInterface.h"

namespace UE::MassEngine::Decal::Private
{
	static void ApplyUpdates(FSceneInterface& InScene, TConstArrayView<FMassDecalUpdate> InUpdates)
	{
		// One render command for every move of the batch, as the end of frame update batches component transforms.
		FSceneInterface::IPrimitiveTransformUpdater* TransformUpdater = InScene.CreatePrimitiveTransformUpdater(InUpdates.Num());
		{
			FSceneInterface::FPrimitiveTransformUpdateScope TransformScope(TransformUpdater);
			for (const FMassDecalUpdate& Update : InUpdates)
			{
				Update.Primitive->UpdateTransform(Update.TransformWithDecalScale);
			}
		}
		InScene.UpdatePrimitiveTransforms(TransformUpdater);

		// After the moves: an instance update captures the bounds of the primitive.
		for (const FMassDecalUpdate& Update : InUpdates)
		{
			if (Update.Values.IsSet())
			{
				TArray<FDecalInstance> Instances;
				Instances.Add(Update.Values.GetValue());
				Update.Primitive->UpdateInstances(0, MoveTemp(Instances));
			}
		}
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
	// The decal scene extension resets path-traced accumulation when decal primitives are added, moved or removed.
	if (!Updates.IsEmpty())
	{
		UE::MassEngine::Decal::Private::ApplyUpdates(*Scene, Updates);
		Updates.Reset();
	}
}

void FMassDecalUpdateContext::UpdateDecal(FMassDecalUpdateContext* InContext, const FMassDecalUpdate& InUpdate, FSceneInterface* InScene)
{
	check(InScene);
	check(InUpdate.Primitive);

	if (InContext)
	{
		checkf(InScene == InContext->Scene, TEXT("Expecting the scene to match the context one"));
		InContext->Updates.Add(InUpdate);
	}
	else
	{
		UE::MassEngine::Decal::Private::ApplyUpdates(*InScene, MakeArrayView(&InUpdate, 1));
	}
}
