// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class FWorldPartitionActorDescInstance;

// Predicates shared by the Mesh Partition outliner filters (ActorOutliner and TEDSOutliner)
namespace UE::MeshPartition::OutlinerFilterUtils
{
// True if the actor carries a modifier component, is a Mesh Partition actor, or is a built section.
MESHPARTITIONEDITOR_API bool IsRelevantToMeshPartition(const AActor& InActor);
MESHPARTITIONEDITOR_API bool IsRelevantToMeshPartition(const FWorldPartitionActorDescInstance& InActorDescInstance);

// True if the actor has at least one modifier component and all of them are bases.
MESHPARTITIONEDITOR_API bool HasOnlyBaseModifiers(const AActor& InActor);
MESHPARTITIONEDITOR_API bool HasOnlyBaseModifiers(const FWorldPartitionActorDescInstance& InActorDescInstance);

// True if the actor is a built Mesh Partition section (preview, compiled, or interactive).
MESHPARTITIONEDITOR_API bool IsBuiltSection(const AActor& InActor);
MESHPARTITIONEDITOR_API bool IsBuiltSection(const FWorldPartitionActorDescInstance& InActorDescInstance);
} // namespace UE::MeshPartition::OutlinerFilterUtils
