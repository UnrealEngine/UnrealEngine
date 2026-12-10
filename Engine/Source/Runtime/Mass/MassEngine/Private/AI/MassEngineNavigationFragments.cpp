// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/MassEngineNavigationFragments.h"

#include "AI/Navigation/NavCollisionBase.h"
#include "AI/NavigationSystemBase.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEngineNavigationFragments)

bool FMassNavigationRelevantParameters::ShouldExportAsObstacle(const UNavCollisionBase& NavCollision) const
{
	return bOverrideNavigationExport ? bForceNavigationObstacle : NavCollision.IsDynamicObstacle();
}

TSubclassOf<UNavAreaBase> FMassNavigationRelevantParameters::GetOverrideNavAreaClass() const
{
	return bOverrideNavAreaClass ? NavAreaClass : nullptr;
}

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
