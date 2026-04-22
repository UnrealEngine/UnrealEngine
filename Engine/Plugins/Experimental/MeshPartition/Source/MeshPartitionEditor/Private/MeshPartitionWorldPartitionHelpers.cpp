// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionWorldPartitionHelpers.h"

#include "EditorBuildUtils.h"
#include "Engine/StaticMesh.h"
#include "Engine/LevelStreaming.h"
#include "MeshPartition.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorModule.h"
#include "MeshPartitionMeshBuilder.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartitionModifierTaskGraph.h"
#include "MeshPartitionTransformerPipeline.h"
#include "MeshPartitionWPActorPropertiesTransformer.h"
#include "Misc/App.h"
#include "SourceControlHelpers.h"
#include "UObject/SavePackage.h"
#include "WorldPartition/RuntimeHashSet/RuntimePartitionLHGrid.h"
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "Algo/ForEach.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "LevelInstance/LevelInstanceActor.h"

namespace UE::MeshPartition::WorldPartitionHelpers
{
	uint32 GetGridCellSize(const UWorld* InWorld, FName InGridName)
	{
		if (InWorld == nullptr)
		{
			return 0;
		}

		// NAME_None is valid: ResolveRuntimePartition maps it to the first (main) grid.

		const UWorldPartition* WorldPartition = InWorld->GetWorldPartition();
		
		if (WorldPartition == nullptr)
		{
			return 0;
		}

		const UWorldPartitionRuntimeHashSet* HashSet = Cast<UWorldPartitionRuntimeHashSet>(WorldPartition->RuntimeHash);
		
		if (HashSet == nullptr)
		{
			return 0;
		}

		const URuntimePartition* Partition = HashSet->ResolveRuntimePartition(InGridName, /*bMainPartitionLayer*/ true);
		
		if (const URuntimePartitionLHGrid* LHGrid = Cast<URuntimePartitionLHGrid>(Partition))
		{
			return LHGrid->GetCellSize();
		}

		return 0;
	}

	uint32 ResolveGridCellSizeFromPipeline(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UWorld* InWorld)
	{
		if (InBuildVariant.TransformerPipeline == nullptr)
		{
			return 0;
		}

		// Find the last FWPActorPropertiesTransformer in the pipeline (iterate in reverse)
		const TArray<TInstancedStruct<MeshPartition::FTransformer>>& Transformers = InBuildVariant.TransformerPipeline->GetTransformers();
		
		for (int32 TransformerIndex = Transformers.Num() - 1; TransformerIndex >= 0; --TransformerIndex)
		{
			if (Transformers[TransformerIndex].GetScriptStruct() == MeshPartition::FWPActorPropertiesTransformer::StaticStruct())
			{
				const FName GridName = Transformers[TransformerIndex].Get<MeshPartition::FWPActorPropertiesTransformer>().GetRuntimeGrid();
				uint32 CellSize = GetGridCellSize(InWorld, GridName);
				
				if (CellSize > 0)
				{
					return CellSize;
				}

				// Fallback: if the named grid was not found, try the main grid
				if (!GridName.IsNone())
				{
					CellSize = GetGridCellSize(InWorld, NAME_None);
				
					if (CellSize > 0)
					{
						UE_LOGF(LogMegaMeshEditor, Warning, "WP grid '%ls' not found — falling back to main grid (cell size %u).",
							   *GridName.ToString(), CellSize);
						
						return CellSize;
					}
				}

				UE_LOGF(LogMegaMeshEditor, Warning, "Could not resolve WP grid cell size for grid '%ls' — skipping grid-aligned splitting.", *GridName.ToString());
				
				return 0;
			}
		}

		return 0;
	}

	TArray<FGridCellEstimate> EstimateGridCells(const FBox& InGroupBounds, double InCellSize)
	{
		TArray<FGridCellEstimate> Cells;

		if (InCellSize <= 0.0 || !InGroupBounds.IsValid)
		{
			return Cells;
		}

		const GridHelpers::FGridDimensions Grid = GridHelpers::ComputeGridDimensions(InGroupBounds, InCellSize);
		Cells.Reserve(Grid.TotalCells);

		UE_LOGF(LogMegaMeshEditor, Verbose, "EstimateGridCells: Bounds [%.1f,%.1f,%.1f]-[%.1f,%.1f,%.1f] CellSize=%.1f → %dx%dx%d = %d cells",
			   InGroupBounds.Min.X, InGroupBounds.Min.Y, InGroupBounds.Min.Z,
			   InGroupBounds.Max.X, InGroupBounds.Max.Y, InGroupBounds.Max.Z,
			   InCellSize, Grid.CellNumber.X, Grid.CellNumber.Y, Grid.CellNumber.Z, Grid.TotalCells);

		for (int32 SectionIndex = 0; SectionIndex < Grid.TotalCells; ++SectionIndex)
		{
			const int32 IndexX = SectionIndex % Grid.CellNumber.X;
			const int32 IndexY = (SectionIndex / Grid.CellNumber.X) % Grid.CellNumber.Y;
			const int32 IndexZ = SectionIndex / (Grid.CellNumber.X * Grid.CellNumber.Y);

			const FIntVector CellCoord = Grid.OriginCoord + FIntVector(IndexX, IndexY, IndexZ);
			const FVector CellMin = Grid.SnappedMin + FVector(IndexX, IndexY, IndexZ) * InCellSize;
			const FVector CellMax = CellMin + FVector(InCellSize);

			Cells.Add({ CellCoord, FBox(CellMin, CellMax) });
		}

		return Cells;
	}

	bool EnsureLevelInstanceActorIsRegistered(AActor* Actor, UWorld* World)
	{
		if (ALevelInstance* LevelInstance = Cast<ALevelInstance>(Actor))
		{
			check(LevelInstance->GetWorld() == World);
			if (ULevelInstanceSubsystem* LIS = World->GetSubsystem<ULevelInstanceSubsystem>())
			{
				ensure(LevelInstance->HasActorRegisteredAllComponents());
				return true;
			}
		}
		return false;
	}

	TSet<ULevelStreaming*> LoadAllLevelInstances(UWorldPartition* WorldPartition, TSet<FWorldPartitionReference>& InOutActorRefs)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadAllLevelInstances);

		check(WorldPartition);
		UWorld* World = WorldPartition->GetWorld();
		check(World);

		TSet<ULevelStreaming*> ProcessedLevelStreamings;

		// first make sure we've registered all existing level instance actors..
		for (FWorldPartitionReference& WPRef : InOutActorRefs)
		{
			EnsureLevelInstanceActorIsRegistered(WPRef.GetActor(), World);
		}

		bool bProcessedNewActors = true;
		while (bProcessedNewActors)
		{
			bProcessedNewActors = false;

			// Make sure all Level Instances loads have completed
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
							UE_LOGF(LogMegaMeshEditor, Verbose, "  LoadedLevel %d '%ls' '%ls' : %d streaming actors", ProcessedLevelStreamings.Num(), *LevelStreaming->GetName(), *LoadedLevel->GetName(), ActorReferences.Num());

							// check if any of the loaded actors were level instances, and if so, check that they are registered
							for (FWorldPartitionReference& WPRef : ActorReferences)
							{
								EnsureLevelInstanceActorIsRegistered(WPRef.GetActor(), World);
							}

							InOutActorRefs.Append(MoveTemp(ActorReferences));
							bProcessedNewActors = true;
						}
						else
						{
							UE_LOGF(LogMegaMeshEditor, Verbose, "  LoadedLevel %d '%ls' '%ls' - no world partition", ProcessedLevelStreamings.Num(), *LevelStreaming->GetName(), *LoadedLevel->GetName());
						}
					}
					else
					{
						UE_LOGF(LogMegaMeshEditor, Verbose, "  LoadedLevel %d '%ls' - no loaded level", ProcessedLevelStreamings.Num(), *LevelStreaming->GetName());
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
			
			if (LoadedLevel == nullptr)
			{
				// The level may not be loaded (e.g. it was streamed out between
				// LoadAllLevelInstances and this iteration).
				continue;
			}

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
						UE_LOGF(LogMegaMeshEditor, Warning, "Modifier %ls in LevelInstanced Level %ls is a BaseModifier and will be ignored.  BaseModifiers are not supported inside of LevelInstances.",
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

	void LoadGroupModifiersViaWorldPartitionRef(MeshPartition::FModifierGroup& InGroup, UWorldPartition* InWorldPartition, TSet<FWorldPartitionReference>& OutActorRefs)
	{
		// Load the modifiers by constructing WorldPartitionRefs to the actors containing them (guarantees the actor stays loaded until we free the refs)
		auto LoadOwnerActor = [InWorldPartition, &OutActorRefs](const MeshPartition::FModifierDesc& Descriptor)
			{
				const FWorldPartitionReference ActorRef(InWorldPartition, Descriptor.OwnerGuid);
				AActor* Actor = ActorRef.GetActor();
				if (Actor)
				{
					OutActorRefs.Add(ActorRef);
				}
				else
				{
					UE_LOGF(LogMegaMeshEditor, Warning, " FAILED to load WP actor with guid [%ls] class:%ls", *Descriptor.OwnerGuid.ToString(), *Descriptor.ClassPath.GetAssetPath().GetAssetName().ToString());
				}
			};

		Algo::ForEach(InGroup.AllModifierDescs(), LoadOwnerActor);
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

		LoadGroupModifiersViaWorldPartitionRef(InGroup, WorldPartition, OutActorRefs);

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

		// By this point, all actors owning a modifier component that are part of this group will have been loaded.		
		// Some of these actors may be LevelInstances.  If so, we need to make sure that they pull in their instanced level.
		// Since streamed in levels will not have actor descriptors that are easily iterable as the modifier groups were being created, they must be searched while loaded for their modifiers:
		LoadAllActorsFromStreamingLevels(InGroup, InMegaMesh, WorldPartition, OutActorRefs, PerActorCallback, PerModifierCallback);

		InGroup.RemoveDisabledModifiers();

		// Now that all modifiers are loaded, resolved all of the modifier pointers (and ensure they are resolved in the target world of our mega mesh)
		InGroup.ProgressToState(MeshPartition::FModifierGroup::EState::ModifiersResolved);

		// check that all modifier descriptors were resolved in the same World as InMegaMesh
		InGroup.ForAllModifiers([World](MeshPartition::UModifierComponent* ModifierComponent)
			{
				if (ensure(ModifierComponent != nullptr))
				{
					UWorld* ModifierWorld = ModifierComponent->GetWorld();
					ensure(ModifierWorld == World);
				}
				return true;
			});
	}
} // namespace UE::MeshPartition::WorldPartitionHelpers