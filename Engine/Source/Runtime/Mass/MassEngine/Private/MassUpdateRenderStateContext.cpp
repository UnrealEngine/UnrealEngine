// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassUpdateRenderStateContext.h"

#include "Mass/EntityManager.h"
#include "MassEngineSceneUtils.h"
#include "SceneInterface.h"

FMassUpdateRenderStateContext::FMassUpdateRenderStateContext(const FMassEntityManager& EntityManager)
	: Scene(UE::MassEngine::GetScene(EntityManager))
{
	if (Scene)
	{
		DestroyContext.Emplace(Scene);
	}
}

FMassUpdateRenderStateContext::~FMassUpdateRenderStateContext()
{
	Process();
}

void FMassUpdateRenderStateContext::AddLightTransformUpdate(FLightSceneDesc&& InUpdate)
{
	checkf(Scene, TEXT("Only a live proxy queues an in-place update, and none exists without a scene"));
	LightTransformUpdates.Add(MoveTemp(InUpdate));
}

void FMassUpdateRenderStateContext::AddLightColorUpdate(FLightSceneColorDesc&& InUpdate)
{
	checkf(Scene, TEXT("Only a live proxy queues an in-place update, and none exists without a scene"));
	LightColorUpdates.Add(MoveTemp(InUpdate));
}

FMassDecalUpdateContext* FMassUpdateRenderStateContext::GetDecalContext()
{
	if (!Scene)
	{
		return nullptr;
	}
	if (!DecalContext.IsSet())
	{
		DecalContext.Emplace(Scene);
	}
	return DecalContext.GetPtrOrNull();
}

void FMassUpdateRenderStateContext::Process()
{
	if (Scene)
	{
		if (!LightTransformUpdates.IsEmpty())
		{
			Scene->BatchUpdateLightTransforms(LightTransformUpdates);
			LightTransformUpdates.Reset();
		}
		if (!LightColorUpdates.IsEmpty())
		{
			Scene->BatchUpdateLightColors(LightColorUpdates);
			LightColorUpdates.Reset();
		}
	}
	if (DecalContext.IsSet())
	{
		DecalContext->Process();
	}
	if (DestroyContext.IsSet())
	{
		DestroyContext->Process();
	}
}
