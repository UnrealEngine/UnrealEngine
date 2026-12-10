// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	if (DecalContext.IsSet())
	{
		DecalContext->Process();
	}
	if (DestroyContext.IsSet())
	{
		DestroyContext->Process();
	}
}
