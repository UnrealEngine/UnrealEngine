// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionWorldPartitionHelpers.h"

#include "EditorBuildUtils.h"
#include "Engine/StaticMesh.h"
#include "Engine/LevelStreaming.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartitionModifierTaskGraph.h"
#include "Misc/App.h"
#include "SourceControlHelpers.h"
#include "UObject/SavePackage.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "Algo/ForEach.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace UE::MeshPartition::WorldPartitionHelpers
{
	TSet<ULevelStreaming*> LoadAllLevelInstances(UWorldPartition* WorldPartition, TSet<FWorldPartitionReference>& InOutActorRefs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAllLevelInstances);

		check(WorldPartition);
		UWorld* World = WorldPartition->GetWorld();
		check(World);

		TSet<ULevelStreaming*> ProcessedLevelStreamings;
		bool bProcessedNewActors = true;
		while (bProcessedNewActors)
		{
			bProcessedNewActors = false;

			// Make sure to load all Level Instances
			World->BlockTillLevelStreamingCompleted();

			// For each Streaming Level, make sure to load its actors if it is a World Partition
			for (ULevelStreaming* LevelStreaming : World->GetStreamingLevels())
			{
				if (!ProcessedLevelStreamings.Contains(LevelStreaming))
				{
					ProcessedLevelStreamings.Add(LevelStreaming);

					if (ULevel* LoadedLevel = LevelStreaming->GetLoadedLevel())
					{
						if (UWorldPartition* LoadedLevelWorldPartition = FWorldPartitionHelpers::GetWorldPartition(LoadedLevel))
						{
							// TODO [chris.tchou] : this loads ALL actors within the level instance.  If we wanted to handle the complexity, we could load just the actors we care about.
							TArray<FWorldPartitionReference> ActorReferences;
							LoadedLevelWorldPartition->LoadAllActors(ActorReferences);
							InOutActorRefs.Append(MoveTemp(ActorReferences));
							bProcessedNewActors = true;
						}
					}
				}
			}
		}

		return ProcessedLevelStreamings;
	}

	void LoadAllActorsFromStreamingLevels(
		MeshPartition::FModifierGroup& InGroup,
		const AMeshPartition* InMegaMesh,
		UWorldPartition* WorldPartition,
		TSet<FWorldPartitionReference>& InOutActorRefs,
		TFunctionRef<void(AActor* Modifier, bool bIsInLevelInstance)> PerActorCallback,
		TFunctionRef<void(MeshPartition::UModifierComponent* Modifier, bool bIsInLevelInstance)> PerModifierCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAllActorsFromStreamingLevels);

		// Note that this currently adds ALL actors within the child level instances to InOutActorRefs (even if not megamesh related)
		TSet<ULevelStreaming*> ProcessedLevelStreamings = LoadAllLevelInstances(WorldPartition, InOutActorRefs);

		const bool bIsInLevelInstance = true;

		// By now, all level instances which are relevant to this group are loaded, and actors inside of these level instances will be loaded.
		// The builder can now search through the newly processed level streamings and check if there are modifiers which should be affecting this group.
		for (ULevelStreaming* LevelStreaming : ProcessedLevelStreamings)
		{
			ULevel* LoadedLevel = LevelStreaming->GetLoadedLevel();
			check(LoadedLevel);

			for (AActor* Actor : LoadedLevel->Actors)
			{
				// Ignore actors that failed to load for some reason
				if (Actor == nullptr)
				{
					continue;
				}

				TInlineComponentArray<MeshPartition::UModifierComponent*> ActorModifiers(Actor);
				int32 FoundModifierCount = 0;
				for (MeshPartition::UModifierComponent* Modifier : ActorModifiers)
				{
					if (Modifier->GetAffectedMeshPartition() != InMegaMesh)
					{
						continue;
					}
					if (Modifier->IsBase())
					{
						UE_LOG(LogMegaMeshEditor, Warning, TEXT("Modifier %s in LevelInstanced Level %s is a BaseModifier and will be ignored.  BaseModifiers are not supported inside of LevelInstances."),
							   *Modifier->GetName(),
							   *LoadedLevel->GetName());
						continue;
					}

					// If this (level-instanced) modifier intersects this group, add it to the modifiers list
					if (Modifier->IntersectsAnyBounds({ InGroup.ComputeBaseBounds() }))
					{
						TConstArrayView<FName> ModifierTypePriorities = InMegaMesh && InMegaMesh->GetMeshPartitionDefinition() ? InMegaMesh->GetMeshPartitionDefinition()->GetModifierTypePriorities() : TConstArrayView<FName>();
						InGroup.AddModifierSorted(ModifierTypePriorities, *Modifier);
					}

					PerModifierCallback(Modifier, bIsInLevelInstance);
					FoundModifierCount++;
				}

				if (FoundModifierCount > 0)
				{
					PerActorCallback(Actor, bIsInLevelInstance);
				}
			}
		}
	}

	void LoadAllRelevantMegaMeshActors(MeshPartition::FModifierGroup& InGroup, const AMeshPartition* InMegaMesh, TSet<FWorldPartitionReference>& OutActorRefs, TFunctionRef<void(AActor* Modifier, bool bIsInLevelInstance)> PerActorCallback, TFunctionRef<void(MeshPartition::UModifierComponent* Modifier, bool bIsInLevelInstance)> PerModifierCallback)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAllRelevantMegaMeshActors);

		if (InMegaMesh == nullptr)
		{
			return;
		}

		UWorld* World = InMegaMesh->GetWorld();
		UWorldPartition* WorldPartition = World->GetWorldPartition();

		// Load the modifiers by constructing WorldPartitionRefs to the actors containing them (guarantees the actor stays loaded until we free the refs)
		auto LoadOwnerActor = [WorldPartition, &OutActorRefs](const MeshPartition::FModifierDesc& Descriptor)
		{
			OutActorRefs.Add(FWorldPartitionReference(WorldPartition, Descriptor.OwnerGuid));
		};

		Algo::ForEach(InGroup.AllModifierDescs(), LoadOwnerActor);

		// Build LookupTable and update ref counts
		const bool bIsNOTInLevelInstance = false;
		for (const FWorldPartitionReference& ActorRef : OutActorRefs)
		{
			AActor* Actor = ActorRef.GetActor();
			if (Actor == nullptr)
			{
				continue;
			}

			TInlineComponentArray<MeshPartition::UModifierComponent*> ActorModifiers(Actor);
			int32 FoundModifierCount = 0;
			for (MeshPartition::UModifierComponent* Modifier : ActorModifiers)
			{
				if (Modifier->GetAffectedMeshPartition() != InMegaMesh)
				{
					continue;
				}

				PerModifierCallback(Modifier, bIsNOTInLevelInstance);
				FoundModifierCount++;
			}
			if (FoundModifierCount > 0)
			{
				PerActorCallback(Actor, bIsNOTInLevelInstance);
			}
		}

		// By this point, all actors owning a modifier component that are part of this group will have been loaded. Some of these actors (namely LevelInstances),
		// can trigger level streaming to occur. Since streamed in levels will not have actor descriptors that are easily iterable as
		// the modifier groups were being created, they must be searched while loaded for their modifiers:
		LoadAllActorsFromStreamingLevels(InGroup, InMegaMesh, WorldPartition, OutActorRefs, PerActorCallback, PerModifierCallback);

		InGroup.RemoveDisabledModifiers();
		// Now that all modifiers are loaded, resolved all of the pointers
		InGroup.ProgressToState(MeshPartition::FModifierGroup::EState::ModifiersResolved);
	}
} // namespace UE::MeshPartition::WorldPartitionHelpers