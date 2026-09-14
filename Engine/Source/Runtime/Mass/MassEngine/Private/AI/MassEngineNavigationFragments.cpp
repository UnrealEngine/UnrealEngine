// Copyright Epic Games, Inc. All Rights Reserved.

#include "AI/MassEngineNavigationFragments.h"

#include "AI/NavigationSystemBase.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineNavigationFragments)

void FMassNavigationRelevantFragment::RegisterOrUpdate(UWorld* World, FNavigationElement&& Element)
{
	if (Handle.IsValid())
	{
		FNavigationSystem::UpdateNavigationElement(World, Handle, MoveTemp(Element));
	}
	else
	{
		Handle = FNavigationSystem::AddNavigationElement(World, MoveTemp(Element));
	}
}

void FMassNavigationRelevantFragment::Release(UWorld* World)
{
	if (Handle.IsValid())
	{
		FNavigationSystem::RemoveNavigationElement(World, Handle);
		Handle.Invalidate();
	}
}
