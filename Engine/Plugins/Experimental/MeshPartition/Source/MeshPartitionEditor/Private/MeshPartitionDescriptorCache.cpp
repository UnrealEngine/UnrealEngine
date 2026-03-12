// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionDescriptorCache.h"

#include "MeshPartition.h"
#include "MeshPartitionEditorModule.h"			// LogMegaMeshEditor
#include "MeshPartitionEditorUtils.h"			// PackageHashIsUpToDate
#include "MeshPartitionDefinition.h"
#include "MeshPartitionMeshBuilder.h"			// FindLayerPriorityIndexFromName
#include "MeshPartitionCompiledSection.h"		// FCompiledSectionDescriptor
#include "MeshPartitionModifierUtils.h"			// ForEachMegaMeshDescInWorldPartition, BetterHashCombine
#include "MeshPartitionEditorSubsystem.h"		// FPIEPathFixer
#include "WorldPartition/WorldPartition.h"
#include "Algo/AnyOf.h"
#include "Algo/ForEach.h"
#include "EngineUtils.h"					// TActorIterator

namespace UE::MeshPartition
{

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
		UE_LOG(LogCore, Warning, TEXT("No MeshPartition Definition provided for %s (%.6s), using default settings."), *InMeshPartition->GetName(), *InMeshPartition->GetActorGuid().ToString());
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
		this->BuildVariants.Add(BuildVariant.Name, MeshPartition::FModifierGrouping(BuildVariant, *MeshPartitionDefinition, AllModifiersGroup));
	}
}

FModifierGrouping::FModifierGrouping(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UMeshPartitionDefinition& Definition, const MeshPartition::FModifierGroup& AllModifiersGroupSorted)
{
	BuildVariantName = InBuildVariant.Name;

	MeshPartition::FBuilderSettings BuilderSettings;
	// these are the only two properties that affect grouping
	BuilderSettings.TypePriorities = Definition.GetModifierTypePriorities();
	BuilderSettings.MaxSectionComplexity = InBuildVariant.MaxSectionComplexity;

	ModifierGroups = BuildModifierGroups(AllModifiersGroupSorted.AllModifierDescs(), BuilderSettings);
}

MeshPartition::FModifierGroup FCachedDescriptors::BuildModifierGroupForBaseModifierPaths(TConstArrayView<FSoftObjectPath> BaseModifierPaths) const
{
	// convert BaseModifierPaths into Descriptors
	TArray<MeshPartition::FModifierDesc> BaseSet;
	{
		for (FSoftObjectPath Path : BaseModifierPaths)
		{
			// NOTE that the base modifier paths passed in have to correspond to serialized paths (they cannot be temporary PIE paths)
			const MeshPartition::FModifierDesc* Desc = AllModifiersGroup.AllModifierDescs().FindByPredicate([&Path](const MeshPartition::FModifierDesc& Desc) { return Desc.ModifierPath == Path; });
			check(Desc);
			BaseSet.Add(*Desc);
		}
	}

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

void FModifierDescriptorCache::AddMeshPartitionToGuidMap(const AMeshPartition* MeshPartition)
{
	if (MeshPartition == nullptr)
	{
		return;
	}

	const FGuid& MeshPartitionGuid = MeshPartition->GetActorGuid();
	if (MeshPartitionGuid.IsValid())
	{
		FSoftObjectPath MeshPartitionPath(MeshPartition);
		GuidToMeshPartitionPath.AddUnique(MeshPartitionGuid, MeshPartitionPath);
	}
}

void FModifierDescriptorCache::UpdateCacheForAllMeshPartitionsInWorld(UWorld* InWorld, TArray<FGuid> *OutAllMeshPartitionGuidsInWorld)
{
	using namespace Utils;

	TMap<FGuid, TTuple<TArray<MeshPartition::FModifierDesc>, TArray<FCompiledSectionDescriptor>>> MeshPartitionsInWorld;
	UWorldPartition* WorldPartition = InWorld->GetWorldPartition();
	if (WorldPartition == nullptr)
	{
		return;
	}

	UE::MeshPartition::EditorUtils::FPIEPathFixer& PIEPathFixer = UMeshPartitionEditorSubsystem::GetPIEPathFixer();
	int32 CompiledSections = 0;
	int32 Modifiers = 0;
	int32 SectionGroups = 0;

	// check if this is a PIE world
	bool bIsPIE = InWorld->IsPlayInEditor();

	// NOTE: this only grabs actor descs from the Main world/level -- not from any level instances
	ForEachMegaMeshDescInWorldPartition(WorldPartition,
		[&MeshPartitionsInWorld, &Modifiers, &PIEPathFixer, bIsPIE](MeshPartition::FModifierDesc& Descriptor)
		{
			if (Descriptor.MegaMeshGuid.IsValid())
			{
				TArray<MeshPartition::FModifierDesc>& ModifierDescriptors = MeshPartitionsInWorld.FindOrAdd(Descriptor.MegaMeshGuid).Get<0>();

				// TODO: this may not correctly modify a level instanced path.. we may need to strip PIE paths from those individually?
				FSoftObjectPath ModifierPath = Descriptor.ModifierPath;
				if (bIsPIE)
				{
					// replace the PIE package name with the non-PIE package name
					PIEPathFixer.FixInPlace(Descriptor.ModifierPath);
				}

				ModifierDescriptors.Add(Descriptor);
				Modifiers++;
			}
		},
		[&MeshPartitionsInWorld, &CompiledSections](FCompiledSectionDescriptor& Descriptor)
		{
			// ignore old descriptors that don't have mesh partition GUID populated
			if (Descriptor.Info.MegaMeshGUID.IsValid())
			{
				TArray<FCompiledSectionDescriptor>& CompiledSectionDescriptors = MeshPartitionsInWorld.FindOrAdd(Descriptor.Info.MegaMeshGUID).Get<1>();
				CompiledSectionDescriptors.Add(Descriptor);
				CompiledSections++;
			}
		});

	// Build the section groups for each mesh partition in the world
	// NOTE: this will not gather spatially streaming AMeshPartition actors
	// (currently only the section actors should be streaming, not the AMeshPartition actor)
	for (TActorIterator<AMeshPartition> It(InWorld); It; ++It)
	{
		const AMeshPartition* MeshPartition = *It;
		const FGuid MeshPartitionGuid = MeshPartition->GetActorGuid();

		// populate the GUID -> MeshPartition with the MeshPartitions that exist in the world
		AddMeshPartitionToGuidMap(MeshPartition);

		TTuple<TArray<MeshPartition::FModifierDesc>, TArray<FCompiledSectionDescriptor>>* Descriptors = MeshPartitionsInWorld.Find(MeshPartitionGuid);
		if ((Descriptors == nullptr) || (Descriptors->Get<0>().Num() <= 0))
		{
			// no descriptors found.. this mesh partition will be empty
			UE_LOG(LogMegaMeshEditor, Warning, TEXT("MeshPartition '%s' (GUID '%s') does not have any modifiers in the world, the MeshPartition will be empty"),
				*FSoftObjectPath(MeshPartition).ToString(),
				*MeshPartitionGuid.ToString());
			continue;
		}

		// and try to build the section groups for it
		FSoftObjectPath ObjectPath(MeshPartition);
		TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(ObjectPath);
		TSharedPtr<MeshPartition::FCachedDescriptors> CacheEntry;
		TConstArrayView<MeshPartition::FModifierDesc> AllModifiersSorted = Descriptors->Get<0>();
		TArray<FCompiledSectionDescriptor>& AllCompiledSections = Descriptors->Get<1>();
		if (CacheEntryPtr == nullptr)
		{
			CacheEntry = MakeShared<MeshPartition::FCachedDescriptors>(MeshPartition, AllModifiersSorted, MoveTemp(AllCompiledSections));
			CachedDescriptors.Emplace(ObjectPath, CacheEntry);
		}
		else
		{
			// TODO: we could validate and/or update the existing section...  for now we just stomp it
			CacheEntry = MakeShared<MeshPartition::FCachedDescriptors>(MeshPartition, AllModifiersSorted, MoveTemp(AllCompiledSections));
			CachedDescriptors.Emplace(ObjectPath, CacheEntry);
		}
	}
	
	UE_LOG(LogCore, Verbose, TEXT("UpdateCacheForAllMeshPartitionsInWorld (%d Modifiers, %d Compiled Sections)"), Modifiers, CompiledSections);

	if (OutAllMeshPartitionGuidsInWorld != nullptr)
	{
		MeshPartitionsInWorld.GetKeys(*OutAllMeshPartitionGuidsInWorld);
	}
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptorsByPath(FSoftObjectPath MeshPartitionPath)
{
	if (TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(MeshPartitionPath))
	{
		return *CacheEntryPtr;
	}
	return nullptr;
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptorsByGuid(FGuid MeshPartitionGUID)
{
	TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = nullptr;

	TArray<FSoftObjectPath> MeshPartitionPaths;
	GuidToMeshPartitionPath.MultiFind(MeshPartitionGUID, MeshPartitionPaths);

	for (FSoftObjectPath MeshPartitionPath : MeshPartitionPaths)
	{
		CacheEntryPtr = CachedDescriptors.Find(MeshPartitionPath);
		if (CacheEntryPtr != nullptr)
		{
			return *CacheEntryPtr;
		}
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
	FSoftObjectPath MeshPartitionPath(MeshPartition);
	
	if (TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(MeshPartitionPath))
	{
		return *CacheEntryPtr;
	}
	else
	{
		// try looking it up by GUID... this will effectively grab the cached descriptors from the editor-world
		FGuid MeshPartitionGuid = MeshPartition->GetActorGuid();
		return GetCachedDescriptorsByGuid(MeshPartitionGuid);
	}
}
} // namespace UE::MeshPartition
