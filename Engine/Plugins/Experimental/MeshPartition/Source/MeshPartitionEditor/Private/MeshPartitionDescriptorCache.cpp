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
FCachedDescriptors::FCachedDescriptors(const AMeshPartition* InMegaMesh)
{
	using namespace Utils;

	check(InMegaMesh != nullptr);
	check(InMegaMesh->GetActorGuid().IsValid());

	UWorld* World = InMegaMesh->GetWorld();
	check(World != nullptr);
	check(!World->IsPlayInEditor());		// we shouldn't be caching descriptors for PIE worlds

	UWorldPartition* WorldPartition = World->GetWorldPartition();
	check(WorldPartition != nullptr)

	const UMeshPartitionDefinition* MeshPartitionDefinition = InMegaMesh->GetMeshPartitionDefinition();
	if (MeshPartitionDefinition == nullptr)
	{
		// UE_LOG(LogCore, Warning, TEXT("No MegaMesh Definition provided for %s (%.6s), using default settings."), *MegaMesh->GetName(), *MegaMesh->GetActorGuid().ToString());
		MeshPartitionDefinition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
	}

	// Grab ALL MegaMeshes present in the world, and find the descriptors for all the modifiers that belong to that megamesh, as well as the current compiled sections
	// (NOTE: This only grabs from the main world - does not include anything from inside level instances. Those are gathered during the LoadActors() step)
	TArray<FCompiledSectionDescriptor> SectionDescs;
	ForEachMegaMeshDescInWorldPartition(WorldPartition,
		[InMegaMesh, this](MeshPartition::FModifierDesc& Descriptor)
		{
			if (Descriptor.MegaMeshGuid == InMegaMesh->GetActorGuid())
			{
				AllModifiersGroup.Add(Descriptor);		// not yet sorted, may add in non-optimal order
			}
		},
		[InMegaMesh, &SectionDescs](FCompiledSectionDescriptor& Descriptor)
		{	if (Descriptor.Info.MegaMeshGUID == InMegaMesh->GetActorGuid())
			{
				SectionDescs.Add(Descriptor);
			}
		});

	// Sort the Modifiers by priority:
	AllModifiersGroup.Sort(MeshPartitionDefinition->GetModifierTypePriorities());

	this->MegaMesh = InMegaMesh;
	this->MegaMeshGuid = InMegaMesh->GetActorGuid();
	this->CompiledSections = MoveTemp(SectionDescs);

	// iterate all build variants
	TConstArrayView<MeshPartition::FCompiledSectionBuildVariant> BuildVariantArray = MeshPartitionDefinition->GetCompiledSectionBuildVariants();
	check(BuildVariantArray.Num() > 0);
	for (const MeshPartition::FCompiledSectionBuildVariant& BuildVariant : BuildVariantArray)
	{
		// Break the MegaMesh into groups
		this->BuildVariants.Add(BuildVariant.Name, MeshPartition::FModifierGrouping(BuildVariant, *MeshPartitionDefinition, AllModifiersGroup));
	}
}

FCachedDescriptors::FCachedDescriptors(const AMeshPartition* InMegaMesh, TConstArrayView<MeshPartition::FModifierDesc> InAllModifiersSorted, TArray<FCompiledSectionDescriptor>&& InCompiledSections)
{
	check(InMegaMesh != nullptr);
	this->MegaMeshGuid = InMegaMesh->GetActorGuid();
	check(this->MegaMeshGuid.IsValid());

	UWorld* World = InMegaMesh->GetWorld();
	check(World != nullptr);

	UWorldPartition* WorldPartition = World->GetWorldPartition();
	check(WorldPartition != nullptr)

	const UMeshPartitionDefinition* MeshPartitionDefinition = InMegaMesh->GetMeshPartitionDefinition();
	if (MeshPartitionDefinition == nullptr)
	{
		UE_LOG(LogCore, Warning, TEXT("No MegaMesh Definition provided for %s (%.6s), using default settings."), *InMegaMesh->GetName(), *InMegaMesh->GetActorGuid().ToString());
		MeshPartitionDefinition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
	}

	// copy the sorted modifier list into the group
	for (const MeshPartition::FModifierDesc& ModifierDesc : InAllModifiersSorted)
	{
		AllModifiersGroup.Add(ModifierDesc);
	}

	// Sort the Modifiers by priority:
	AllModifiersGroup.Sort(MeshPartitionDefinition->GetModifierTypePriorities());

	// Break the MegaMesh into groups
	this->MegaMesh = InMegaMesh;
	this->MegaMeshGuid = InMegaMesh->GetActorGuid();
	this->CompiledSections = MoveTemp(InCompiledSections);

	// iterate all build variants
	TConstArrayView<MeshPartition::FCompiledSectionBuildVariant> BuildVariantArray = MeshPartitionDefinition->GetCompiledSectionBuildVariants();
	check(BuildVariantArray.Num() > 0);
	for (const MeshPartition::FCompiledSectionBuildVariant& BuildVariant : BuildVariantArray)
	{
		// Break the MegaMesh into groups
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

void FModifierDescriptorCache::AddMegaMeshToGuidMap(const AMeshPartition* MegaMesh)
{
	if (MegaMesh == nullptr)
	{
		return;
	}

	const FGuid& MegaMeshGuid = MegaMesh->GetActorGuid();
	if (MegaMeshGuid.IsValid())
	{
		FSoftObjectPath MegaMeshPath(MegaMesh);
		GuidToMegaMesh.AddUnique(MegaMeshGuid, MegaMeshPath);
	}
}

void FModifierDescriptorCache::UpdateCacheForAllMegaMeshesInWorld(UWorld* InWorld, TArray<FGuid> *OutAllMegaMeshGuidsInWorld)
{
	using namespace Utils;

	TMap<FGuid, TTuple<TArray<MeshPartition::FModifierDesc>, TArray<FCompiledSectionDescriptor>>> MegaMeshesInWorld;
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
		[&MegaMeshesInWorld, &Modifiers, &PIEPathFixer, bIsPIE](MeshPartition::FModifierDesc& Descriptor)
		{
			if (Descriptor.MegaMeshGuid.IsValid())
			{
				TArray<MeshPartition::FModifierDesc>& ModifierDescriptors = MegaMeshesInWorld.FindOrAdd(Descriptor.MegaMeshGuid).Get<0>();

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
		[&MegaMeshesInWorld, &CompiledSections](FCompiledSectionDescriptor& Descriptor)
		{
			// ignore old descriptors that don't have megamesh GUID populated
			if (Descriptor.Info.MegaMeshGUID.IsValid())
			{
				TArray<FCompiledSectionDescriptor>& CompiledSectionDescriptors = MegaMeshesInWorld.FindOrAdd(Descriptor.Info.MegaMeshGUID).Get<1>();
				CompiledSectionDescriptors.Add(Descriptor);
				CompiledSections++;
			}
		});

	// Build the section groups for each megamesh in the world
	// NOTE: this will not gather spatially streaming AMegaMesh actors
	// (currently only the section actors should be streaming, not the AMegaMesh actor)
	for (TActorIterator<AMeshPartition> It(InWorld); It; ++It)
	{
		const AMeshPartition* MegaMesh = *It;
		const FGuid MegaMeshGuid = MegaMesh->GetActorGuid();

		// populate the GUID -> MegaMesh with the MegaMeshes that exist in the world
		AddMegaMeshToGuidMap(MegaMesh);

		TTuple<TArray<MeshPartition::FModifierDesc>, TArray<FCompiledSectionDescriptor>>* Descriptors = MegaMeshesInWorld.Find(MegaMeshGuid);
		if ((Descriptors == nullptr) || (Descriptors->Get<0>().Num() <= 0))
		{
			// no descriptors found.. this megamesh will be empty
			UE_LOG(LogMegaMeshEditor, Warning, TEXT("MegaMesh '%s' (GUID '%s') does not have any modifiers in the world, the megamesh will be empty"),
				*FSoftObjectPath(MegaMesh).ToString(),
				*MegaMeshGuid.ToString());
			continue;
		}

		// and try to build the section groups for it
		FSoftObjectPath ObjectPath(MegaMesh);
		TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(ObjectPath);
		TSharedPtr<MeshPartition::FCachedDescriptors> CacheEntry;
		TConstArrayView<MeshPartition::FModifierDesc> AllModifiersSorted = Descriptors->Get<0>();
		TArray<FCompiledSectionDescriptor>& AllCompiledSections = Descriptors->Get<1>();
		if (CacheEntryPtr == nullptr)
		{
			CacheEntry = MakeShared<MeshPartition::FCachedDescriptors>(MegaMesh, AllModifiersSorted, MoveTemp(AllCompiledSections));
			CachedDescriptors.Emplace(ObjectPath, CacheEntry);
		}
		else
		{
			// TODO: we could validate and/or update the existing section...  for now we just stomp it
			CacheEntry = MakeShared<MeshPartition::FCachedDescriptors>(MegaMesh, AllModifiersSorted, MoveTemp(AllCompiledSections));
			CachedDescriptors.Emplace(ObjectPath, CacheEntry);
		}
	}
	
	UE_LOG(LogCore, Verbose, TEXT("UpdateCacheForAllMegaMeshesInWorld (%d Modifiers, %d Compiled Sections)"), Modifiers, CompiledSections);

	if (OutAllMegaMeshGuidsInWorld != nullptr)
	{
		MegaMeshesInWorld.GetKeys(*OutAllMegaMeshGuidsInWorld);
	}
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptorsByPath(FSoftObjectPath MegaMeshPath)
{
	if (TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(MegaMeshPath))
	{
		return *CacheEntryPtr;
	}
	return nullptr;
}

TSharedPtr<MeshPartition::FCachedDescriptors> FModifierDescriptorCache::GetCachedDescriptorsByGuid(FGuid MegaMeshGUID)
{
	TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = nullptr;

	TArray<FSoftObjectPath> MegaMeshPaths;
	GuidToMegaMesh.MultiFind(MegaMeshGUID, MegaMeshPaths);

	for (FSoftObjectPath MegaMeshPath : MegaMeshPaths)
	{
		CacheEntryPtr = CachedDescriptors.Find(MegaMeshPath);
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
	const AMeshPartition* MegaMesh)
{
	check(MegaMesh);
	FSoftObjectPath MegaMeshPath(MegaMesh);
	
	if (TSharedPtr<MeshPartition::FCachedDescriptors>* CacheEntryPtr = CachedDescriptors.Find(MegaMeshPath))
	{
		return *CacheEntryPtr;
	}
	else
	{
		// try looking it up by GUID... this will effectively grab the cached descriptors from the editor-world
		FGuid MegaMeshGuid = MegaMesh->GetActorGuid();
		return GetCachedDescriptorsByGuid(MegaMeshGuid);
	}
}
} // namespace UE::MeshPartition
