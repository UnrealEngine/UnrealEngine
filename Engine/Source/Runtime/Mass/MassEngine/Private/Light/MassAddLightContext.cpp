// Copyright Epic Games, Inc. All Rights Reserved.

#include "Light/MassAddLightContext.h"

#include "CoreGlobals.h"
#include "LightSceneDesc.h"
#include "Misc/AssertionMacros.h"
#include "SceneInterface.h"

FMassAddLightContext::FMassAddLightContext(const TNotNull<FSceneInterface*> InScene)
	: Scene(InScene)
{
}

FMassAddLightContext::~FMassAddLightContext()
{
	check(IsInGameThread());
	Process();
}

void FMassAddLightContext::Process()
{
	if (!Lights.IsEmpty())
	{
		Scene->BatchAddLights(Lights);
		Lights.Reset();
	}
}

void FMassAddLightContext::Reserve(const int32 InNum)
{
	Lights.Reserve(Lights.Num() + InNum);
}

void FMassAddLightContext::Add(FLightSceneDesc&& InLightSceneDesc)
{
	check(InLightSceneDesc.SceneProxy);
	Lights.Add(MoveTemp(InLightSceneDesc));
}
