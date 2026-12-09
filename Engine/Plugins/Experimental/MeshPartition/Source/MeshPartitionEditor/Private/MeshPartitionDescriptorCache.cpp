// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionDescriptorCache.h"

#include "MeshPartition.h"
#include "MeshPartitionEditorModule.h"			// LogMegaMeshEditor
#include "MeshPartitionEditorUtils.h"			// PackageHashIsUpToDate
#include "MeshPartitionDefinition.h"
#include "MeshPartitionMeshBuilder.h"			// FindLayerPriorityIndexFromName
#include "MeshPartitionCompiledSection.h"		// FCompiledSectionDescriptor
#include "MeshPartitionModifierUtils.h"			// ForEachMegaMeshDescInWorldPartition, BetterHashCombine
#include "MeshPartitionEditorSubsystem.h"		// FPIEPathFixer
#include "MeshPartitionClusterActorDesc.h"		// FClusterActorDesc, FClusterDescInfo
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "Algo/AnyOf.h"
#include "Algo/ForEach.h"
#include "EngineUtils.h"					// TActorIterator
#include "MeshPartitionWorldPartitionHelpers.h"

namespace UE::MeshPartition
{

TArray<MeshPartition::FSectionDescriptor> GenerateSectionDescriptorsFromPipeline(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const FModifierGroup& InModifierGroup, const UWorld* InWorld)
{
	const FBox GroupBounds = InModifierGroup.ComputeBaseBounds();
	const MeshPartition::FGridSettings GridSettings = WorldPartitionHelpers::ResolveGridFromPipeline(InBuildVariant, InWorld);

	MeshPartition::FSectionDescriptor Section;
	Section.ModifierGroup = InModifierGroup;

	if (!GridSettings.IsGridSplit())
	{
		Section.Bounds = GroupBounds;
		return { Section };
	}

	const FBox MaxMeshBounds = InModifierGroup.ComputeMaxMeshBounds();

	const GridHelpers::FGridDimensions GridDimensions = GridHelpers::ComputeGridDimensions(GroupBounds, GridSettings, FTransform::Identity);

	TArray<MeshPartition::FSectionDescriptor> SectionDescriptors;
	SectionDescriptors.Reserve(GridDimensions.TotalCells);

	for (int32 Z = 0; Z < GridDimensions.CellNumber.Z; ++Z)
	{
		for (int32 Y = 0; Y < GridDimensions.CellNumber.Y; ++Y)
		{
			for (int32 X = 0; X < GridDimensions.CellNumber.X; ++X)
			{
				const FVector CellMin = GridDimensions.SnappedMin + FVector(X, Y, Z) * GridDimensions.CellExtent;
				const FBox CellBounds = GroupBounds.Overlap(FBox(CellMin, CellMin + GridDimensions.CellExtent));

				if (CellBounds.IsValid)
				{
					MeshPartition::FSectionDescriptor& NewSection = SectionDescriptors.Emplace_GetRef(Section);
					NewSection.Bounds = CellBounds;

					// Keep geometry that modifiers move past the group's base bounds in the outermost cells.
					NewSection.CutBounds = CellBounds;
					const FIntVector CellCoord(X, Y, Z);
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						if (CellCoord[Axis] == 0)
						{
							NewSection.CutBounds.Min[Axis] = MaxMeshBounds.Min[Axis];
						}
						if (CellCoord[Axis] == GridDimensions.CellNumber[Axis] - 1)
						{
							NewSection.CutBounds.Max[Axis] = MaxMeshBounds.Max[Axis];
						}
					}
				}
			}
		}
	}

	return SectionDescriptors;
}

FCachedDescriptors::FCachedDescriptors(const AMeshPartition* InMeshPartition, TConstArrayView<MeshPartition::FModifierDesc> InAllModifiersSorted, TArray<FCompiledSectionDescriptor>&& InCompiledSections)
{
	check(InMeshPartition != nullptr);
	this->MeshPartitionActor = InMeshPartition;
	this->MeshPartitionGUID = InMeshPartition->GetActorGuid();
	check(this->MeshPartitionGUID.IsValid());

	UWorld* World = InMeshPartition->GetWorld();
	check(World != nullptr);

	UWorldPartition* WorldPartition = World->GetWorldPartition();
	check(WorldPartition != nullptr)

	const UMeshPartitionDefinition* MeshPartitionDefinition = InMeshPartition->GetMeshPartitionDefinition();
	if (MeshPartitionDefinition == nullptr)
	{
		UE_LOGF(LogCore, Warning, "No MeshPartition Definition provided for %ls (%.6ls), using default settings.", *InMeshPartition->GetName(), *InMeshPartition->GetActorGuid().ToString());
		MeshPartitionDefinition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
	}

	// copy the sorted modifier list into the group
	for (const MeshPartition::FModifierDesc& ModifierDesc : InAllModifiersSorted)
	{
		AllModifiersGroup.Add(ModifierDesc);
	}

	// Sort the Modifiers by priority:
	AllModifiersGroup.Sort(MeshPartitionDefinition->GetModifierTypePriorities());

	this->CompiledSections = MoveTemp(InCompiledSections);

	// iterate all build variants
	TConstArrayView<MeshPartition::FCompiledSectionBuildVariant> BuildVariantArray = MeshPartitionDefinition->GetCompiledSectionBuildVariants();
	check(BuildVariantArray.Num() > 0);
	for (const MeshPartition::FCompiledSectionBuildVariant& BuildVariant : BuildVariantArray)
	{
		// break the Mesh Partition into groups, using the build variant settings
		this->BuildVariants.Add(BuildVariant.Name, MeshPartition::FModifierGrouping(BuildVariant, *MeshPartitionDefinition, AllModifiersGroup, World));
	}
}

FModifierGrouping::FModifierGrouping(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UMeshPartitionDefinition& Definition, const MeshPartition::FModifierGroup& AllModifiersGroupSorted, const UWorld* InWorld)
{
	BuildVariantName = InBuildVariant.Name;

	MeshPartition::FBuilderSettings BuilderSettings;
	// these are the only two properties that affect grouping
	BuilderSettings.TypePriorities = Definition.GetModifierTypePriorities();
	BuilderSettings.MaxSectionComplexity = InBuildVariant.MaxSectionComplexity;

	TArray<MeshPartition::FModifierGroup> ModifierGroups = BuildModifierGroups(AllModifiersGroupSorted.AllModifierDescs(), BuilderSettings);

	for (MeshPartition::FModifierGroup& Group : ModifierGroups)
	{
		SectionDescriptors.Append(MeshPartition::GenerateSectionDescriptorsFromPipeline(InBuildVariant, Group, InWorld));
	}
}

MeshPartition::FModifierGroup FCachedDescriptors::BuildModifierGroupForBaseModifierPaths(TConstArrayView<FSoftObjectPath> BaseModifierPaths) const
{
	// convert BaseModifierPaths into Descriptors, in AllModifiersGroup's modifier order
	// NOTE that the base modifier paths passed in have to correspond to serialized paths (they cannot be temporary PIE paths)
	TArray<MeshPartition::FModifierDesc> BaseSet;
	for (const MeshPartition::FModifierDesc& Desc : AllModifiersGroup.AllModifierDescs())
	{
		if (BaseModifierPaths.Contains(Desc.ModifierPath))
		{
			BaseSet.Add(Desc);
		}
	}
	check(BaseSet.Num() == BaseModifierPaths.Num());

	return BuildModifierGroupForBase(BaseSet, AllModifiersGroup.ModifierDescs());
}

void FCachedDescriptors::ForAllBuildVariants(TFunctionRef<bool(const MeshPartition::FModifierGrouping&)> InFunc) const
{
	using FVariantNameCachedBuildVariantPair = TPair<FName, MeshPartition::FModifierGrouping>;

	TArray<FName> Keys;
	Keys.Reserve(BuildVariants.Num());
	for (const FVariantNameCachedBuildVariantPair& VariantNameCachedBuildVariantPair : BuildVariants)
	{
		Keys.Emplace(VariantNameCachedBuildVariantPair.Key);
	}

	for (const FName& Key : Keys)
	{
		const MeshPartition::FModifierGrouping* BuildVariant = BuildVariants.Find(Key);

		if (BuildVariant == nullptr)
		{
			continue;
		}

		if (!InFunc(*BuildVariant))
		{
			return;
		}
	}
}

static TMap<FSoftObjectPath, MeshPartition::FClusterDescInfo> GatherClusterInfoByPath(UWorldPartition* InWorldPartition,
	UE::MeshPartition::EditorUtils::FPIEPathFixer* InPIEPathFixer = nullptr)
{
	TMap<FSoftObjectPath, MeshPartition::FClusterDescInfo> ClusterInfoByPath;
	if (InWorldPartition == nullptr)
	{
		return ClusterInfoByPath;
	}

	// Same scope as the modifier traversal below. Members inside level instances resolve through their loaded cluster instead.
	FWorldPartitionHelpers::ForEachActorDescInstance(InWorldPartition,
		[&ClusterInfoByPath, &InPIEPathFixer](const FWorldPartitionActorDescInstance* ActorDescInstance)
		{
			if (const MeshPartition::FClusterActorDesc* ClusterDesc = MeshPartition::FClusterActorDesc::GetFromActorDescInstance(*ActorDescInstance))
			{
				FSoftObjectPath ClusterPath = ActorDescInstance->GetActorSoftPath();
				if (InPIEPathFixer)
				{
					InPIEPathFixer->FixInPlace(ClusterPath);
				}
				ClusterInfoByPath.Add(MoveTemp(ClusterPath), ClusterDesc->GetInfo());
			}
			return true;
		});

	return ClusterInfoByPath;
}

void FModifierDescriptorCache::UpdateCacheForAllMeshPartitionsInWorld(UWorld* InWorld, TArray<FGuid> *OutAllMeshPartitionGuidsInWorld)
{
	using namespace Utils;

	TMap<FGuid, TArray<MeshPartition::FModifierDesc>> ModifiersByMeshPartitionGuid;

	TMap<FSoftObjectPath, TArray<FCompiledSectionDescriptor>> CompiledSectionsByMeshPartitionPath;

	UWorldPartition* WorldPartition = InWorld->GetWorldPartition();
	if (WorldPartition == nullptr)
	{
		return;
	}

	UE::MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
	int32 CompiledSections = 0;
	int32 Modifiers = 0;

	// check if this is a PIE world
	bool bIsPIE = InWorld->IsPlayInEditor();
	
	const TMap<FSoftObjectPath, MeshPartition::FClusterDescInfo> ClusterInfoByPath = GatherClusterInfoByPath(WorldPartition, bIsPIE ? &PIEPathFixer : nullptr);

	// NOTE: this only grabs actor descs from the Main world/level -- not from any level instances
	ForEachMegaMeshDescInWorldPartition(WorldPartition,
		[&ModifiersByMeshPartitionGuid, &Modifiers, &PIEPathFixer, bIsPIE, &ClusterInfoByPath](MeshPartition::FModifierDesc& Descriptor)
		{
			if (Descriptor.MegaMeshGuid.IsValid())
			{
				TArray<MeshPartition::FModifierDesc>& ModifierDescriptors = ModifiersByMeshPartitionGuid.FindOrAdd(Descriptor.MegaMeshGuid);

				// TODO: this may not correctly modify a level instanced path.. we may need to strip PIE paths from those individually?
				if (bIsPIE)
				{
					// replace the PIE package name with the non-PIE package name
					PIEPathFixer.FixInPlace(Descriptor.ModifierPath);
					PIEPathFixer.FixInPlace(Descriptor.ClusterPath);
				}

				// Take the cluster's shared priority layer / sub-priority before grouping and sorting, with nothing loaded.
				ResolveClusteredModifierDescriptor(Descriptor, ClusterInfoByPath);

				ModifierDescriptors.Add(Descriptor);
				Modifiers++;
			}
		},
		[&CompiledSectionsByMeshPartitionPath, &CompiledSections](FCompiledSectionDescriptor& Descriptor)
		{
			// ignore old descriptors from before the mesh partition path was recorded (FCustomVersion::AddedMeshPartitionPathToBuildInfo);
			// we have no identity we can trust for those, so they are left out and will be rebuilt
			if (!Descriptor.Info.MegaMeshPath.IsValid())
			{
				return;
			}

			Descriptor.Info.MegaMeshPath = EditorUtils::GetEditorMeshPartitionPath(Descriptor.Info.MegaMeshPath);

			CompiledSectionsByMeshPartitionPath.FindOrAdd(Descriptor.Info.MegaMeshPath).Add(Descriptor);
			CompiledSections++;
		});

	// Build the section descriptors for each mesh partition in the world
	// NOTE: this will not gather spatially streaming AMeshPartition actors
	// (currently only the section actors should be streaming, not the AMeshPartition actor)
	for (TActorIterator<AMeshPartition> It(InWorld); It; ++It)
	{
		const AMeshPartition* MeshPartition = *It;
		const FGuid MeshPartitionGuid = MeshPartition->GetActorGuid();

		const FSoftObjectPath MeshPartitionPath = EditorUtils::GetEditorMeshPartitionPath(MeshPartition);

		TArray<MeshPartition::FModifierDesc>* ModifierDescriptors = ModifiersByMeshPartitionGuid.Find(MeshPartitionGuid);
		if ((ModifierDescriptors == nullptr) || ModifierDescriptors->IsEmpty())
		{
			// No descriptors found, so drop any stale entry from a previous update
			CachedDescriptors.Remove(MeshPartitionPath);

			UE_LOGF(LogMegaMeshEditor, Warning, "MeshPartition '%ls' (GUID '%ls') does not have any modifiers in the world, the MeshPartition will be empty",
				*MeshPartitionPath.ToString(),
				*MeshPartitionGuid.ToString());
			continue;
		}

		TArray<FCompiledSectionDescriptor> AllCompiledSections;
		if (TArray<FCompiledSectionDescriptor>* CompiledSectionDescriptors = CompiledSectionsByMeshPartitionPath.Find(MeshPartitionPath))
		{
			AllCompiledSections = MoveTemp(*CompiledSectionDescriptors);
		}

		// TODO: if there is an existing entry we could validate and/or update it...  for now we just stomp it
		TConstArrayView<MeshPartition::FModifierDesc> AllModifiersSorted = *ModifierDescriptors;
		CachedDescriptors.Emplace(MeshPartitionPath, MakeShared<MeshPartition::FCachedDescriptors>(MeshPartition, AllModifiersSorted, MoveTemp(AllCompiledSections)));
	}
	
	UE_LOGF(LogCore, Verbose, "UpdateCacheForAllMeshPartitionsInWorld (%d Modifiers, %d Compiled Sections)", Modifiers, CompiledSections);

	if (OutAllMeshPartitionGuidsInWorld != nullptr)
	{
		ModifiersByMeshPartitionGuid.GetKeys(*OutAllMeshPartitionGuidsInWorld);
	}
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptorsByPath(FSoftObjectPath MeshPartitionPath)
{
	if (TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(EditorUtils::GetEditorMeshPartitionPath(MeshPartitionPath)))
	{
		return *CacheEntryPtr;
	}
	return nullptr;
}

void FModifierDescriptorCache::ForAllCachedDescriptors(TFunctionRef<bool(const FSoftObjectPath&, const TSharedPtr<MeshPartition::FCachedDescriptors>&)> InFunc) const
{
	using FMeshPartitionDescriptorsPair = TPair<FSoftObjectPath, TSharedPtr<MeshPartition::FCachedDescriptors>>;

	TArray<FSoftObjectPath> Keys;

    Keys.Reserve(CachedDescriptors.Num());

	for (const FMeshPartitionDescriptorsPair& MeshPartitionDescriptorsPair : CachedDescriptors)
	{
		Keys.Emplace(MeshPartitionDescriptorsPair.Key);
	}

	for (const FSoftObjectPath& Key : Keys)
	{
		const TSharedPtr<MeshPartition::FCachedDescriptors>* CachedDescriptor = CachedDescriptors.Find(Key);

		if (CachedDescriptor == nullptr)
		{
			continue;
		}

		if (!InFunc(Key, *CachedDescriptor))
		{
			return;
		}
	}
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptors(
	const AMeshPartition* MeshPartition)
{
	check(MeshPartition);
	return GetCachedDescriptorsByPath(FSoftObjectPath(MeshPartition));
}

} // namespace UE::MeshPartition
