// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"

class UWorldPartition;
class FWorldPartitionActorDescInstance;
class IAssetRegistry;

namespace UE::MeshPartition
{
struct FCompiledSectionDescriptor;
class UModifierComponent;
struct FCachedDescriptors;
class ACompiledSection;

struct FModifierGrouping
{
	// NOTE: this struct is copy-on-write so it is thread-safe after construction
	// (and in general won't be deallocated as long as you hold a TSharedPtr to the parent MeshPartition::FCachedDescriptors struct)

public:
	FModifierGrouping(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UMeshPartitionDefinition& InDefinition, const MeshPartition::FModifierGroup& AllModifiersGroupSorted);

private:
	FName BuildVariantName;

	// section groups for this build variant
	TArray<MeshPartition::FModifierGroup> ModifierGroups;

private:

public:
	TConstArrayView<MeshPartition::FModifierGroup> GetModifierGroups() const { return ModifierGroups; }

	FName GetBuildVariantName() const { return BuildVariantName; }
};

struct FCachedDescriptors
{
	// NOTE: this struct is copy-on-write so it is thread-safe after construction (as long as you hold a TSharedPtr to it)

public:
	FCachedDescriptors(const AMeshPartition* InMegaMesh);
	FCachedDescriptors(const AMeshPartition* InMegaMesh, TConstArrayView<MeshPartition::FModifierDesc> InAllModifiersSorted, TArray<FCompiledSectionDescriptor>&& InCompiledSections);

private:
	FGuid MegaMeshGuid;
	TSoftObjectPtr<const AMeshPartition> MegaMesh;

	// group containing all existing modifiers (including both base and non-base modifiers)
	MeshPartition::FModifierGroup AllModifiersGroup;

	// all existing compiled section descriptors
	TArray<FCompiledSectionDescriptor> CompiledSections;

	// section groups for each build variant
	TMap<FName, MeshPartition::FModifierGrouping> BuildVariants;

public:
	MeshPartition::FModifierGroup BuildModifierGroupForBaseModifierPaths(TConstArrayView<FSoftObjectPath> BaseModifierPaths) const;

	TConstArrayView<FModifierDesc> GetAllModifiers() const
	{
		return AllModifiersGroup.AllModifierDescs();
	}

	TConstArrayView<FModifierDesc> GetAllBaseModifiers() const
	{
		return AllModifiersGroup.BaseDescs();
	}

	TConstArrayView<FCompiledSectionDescriptor> GetCompiledSections() const
	{
		return CompiledSections;
	}

	const MeshPartition::FModifierGrouping* GetCachedBuildVariant(const FName& InBuildVariantName) const
	{
		if (const MeshPartition::FModifierGrouping* CachedBuildVariant = BuildVariants.Find(InBuildVariantName))
		{
			return CachedBuildVariant;
		}
		return nullptr;
	}

	TConstArrayView<MeshPartition::FModifierGroup> GetModifierGroups(const MeshPartition::FCompiledSectionBuildVariant& BuildVariant) const
	{
		if (const MeshPartition::FModifierGrouping* CachedBuildVariant = BuildVariants.Find(BuildVariant.Name))
		{
			return CachedBuildVariant->GetModifierGroups();
		}
		// no entry, return empty array
		return TConstArrayView<MeshPartition::FModifierGroup>();
	}

	FSoftObjectPath GetMegaMeshPath() const
	{
		return MegaMesh.GetUniqueID();
	}

	FGuid GetMegaMeshGUID() const
	{
		return MegaMeshGuid;
	}

	void ForAllBuildVariants(TFunctionRef<bool(const MeshPartition::FModifierGrouping&)> InFunc) const;
};

struct FModifierDescriptorCache
{
public:
	// returns an array of the mega mesh guids that exist in the world
	void UpdateCacheForAllMegaMeshesInWorld(UWorld* World, TArray<FGuid>* OutAllMegaMeshGuidsInWorld = nullptr);

	TSharedPtr<MeshPartition::FCachedDescriptors> GetCachedDescriptors(const AMeshPartition* MegaMesh);
	TSharedPtr<MeshPartition::FCachedDescriptors> GetCachedDescriptorsByPath(FSoftObjectPath MegaMeshPath);
	TSharedPtr<MeshPartition::FCachedDescriptors> GetCachedDescriptorsByGuid(FGuid MegaMeshGUID);

	void ForAllCachedDescriptors(TFunctionRef<bool(const FSoftObjectPath&, const TSharedPtr<MeshPartition::FCachedDescriptors>&)> InFunc) const;

private:
	void AddMegaMeshToGuidMap(const AMeshPartition* MegaMesh);

private:
	// Mapping from MegaMeshGuid (ActorGuid of AMeshPartition actor) to the soft object (path) pointer to the AMeshPartition.  Populated by cached megameshes.
	// This can have multiple entries -- for example when a world is duplicated, like when PIE, the same GUID maps to a new object path.
	TMultiMap<FGuid, FSoftObjectPath> GuidToMegaMesh;

	// mapping storing the cached descriptors for each mega mesh actor
	TMap<FSoftObjectPath, TSharedPtr<MeshPartition::FCachedDescriptors>> CachedDescriptors;

};
} // namespace UE::MeshPartition

