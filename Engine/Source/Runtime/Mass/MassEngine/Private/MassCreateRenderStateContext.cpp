// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCreateRenderStateContext.h"

#include "Engine/World.h"
#include "Mass/EntityManager.h"
#include "MassEngineSceneUtils.h"

FMassCreateRenderStateContext::FMassCreateRenderStateContext(const FMassEntityManager& EntityManager)
	: World(EntityManager.GetWorld())
	, Scene(UE::MassEngine::GetScene(EntityManager))
	, PrimitiveContext(nullptr)
{
}

FMassCreateRenderStateContext::~FMassCreateRenderStateContext()
{
	Process();
}

FRegisterComponentContext& FMassCreateRenderStateContext::GetPrimitiveContext()
{
	if (!PrimitiveContext.IsInitialized())
	{
		checkf(World, TEXT("A primitive cannot be added without a world"));
		PrimitiveContext.Initialize(World);
	}
	return PrimitiveContext;
}

FMassDecalUpdateContext* FMassCreateRenderStateContext::GetDecalContext()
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

void FMassCreateRenderStateContext::Process()
{
	if (PrimitiveContext.IsInitialized())
	{
		PrimitiveContext.Process();
	}
	if (DecalContext.IsSet())
	{
		DecalContext->Process();
	}
}
