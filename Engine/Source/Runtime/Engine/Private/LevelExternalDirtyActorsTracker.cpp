// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LevelExternalDirtyActorsTracker.h"

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "UObject/GarbageCollection.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"

static bool ShouldTrackExternalDirtyActors(const ULevel* InLevel)
{
	if (!InLevel || InLevel->IsTemplate() || !InLevel->OwningWorld)
	{
		return false;
	}

	// UWorldPartition covers its own levels, including the Level Instance levels a partitioned world loads.
	if (InLevel->GetWorldPartition() || InLevel->OwningWorld->IsPartitionedWorld())
	{
		return false;
	}

	const bool bIsInteractiveEditor = GIsEditor && !IsRunningCommandlet();
	const bool bIsEditorWorld = !InLevel->OwningWorld->IsGameWorld();

	return bIsInteractiveEditor && bIsEditorWorld && InLevel->IsUsingExternalActors();
}

FLevelExternalDirtyActorsTracker::FLevelExternalDirtyActorsTracker(ULevel* InLevel)
	: Super(InLevel, InLevel)
{
}

TPimplPtr<FLevelExternalDirtyActorsTracker> FLevelExternalDirtyActorsTracker::CreateIfNecessary(ULevel* InLevel)
{
	if (!ShouldTrackExternalDirtyActors(InLevel))
	{
		return nullptr;
	}

	return MakePimpl<FLevelExternalDirtyActorsTracker>(InLevel);
}

void FLevelExternalDirtyActorsTracker::AddReferencedObjects(FReferenceCollector& Collector) const
{
	// Report only while collecting, so the pinned actors never show up as real references elsewhere.
	if (!IsGarbageCollecting())
	{
		return;
	}

	Collector.AllowEliminatingReferences(false);

	for (const TPair<TWeakObjectPtr<AActor>, FGuid>& DirtyActorPair : GetDirtyActors())
	{
		if (TObjectPtr<AActor> DirtyActor = DirtyActorPair.Key.Get(/*bEvenIfGarbage=*/true))
		{
			Collector.AddReferencedObject(DirtyActor);
		}
	}

	Collector.AllowEliminatingReferences(true);
}

#endif // WITH_EDITOR
