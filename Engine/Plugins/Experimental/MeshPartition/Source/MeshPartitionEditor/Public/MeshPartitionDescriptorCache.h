// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPtr.h"
#include "MeshPartitionModifierDescriptors.h"
#include "MeshPartition.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionHashUtils.h"

class UWorld;
class UWorldPartition;
class FWorldPartitionActorDescInstance;
class IAssetRegistry;

namespace UE::MeshPartition
{
struct FCompiledSectionDescriptor;
class UModifierComponent;
struct FCachedDescriptors;
class ACompiledSection;

struct FSectionDescriptor
{
	FBox Bounds = FBox(ForceInit);
	MeshPartition::FModifierGroup ModifierGroup;

	// Box to cut the section mesh to, or invalid if the section doesn't need to be cut.
	FBox CutBounds = FBox(ForceInit);

	const FBox& GetWorldBounds() const
	{
		return Bounds;
	}

	FGuid Hash() const
	{
		FBlake3 Hasher;

		AppendHash(Hasher, Bounds);
		AppendHash(Hasher, CutBounds);

		return FGuid::NewGuidFromHash(Hasher.Finalize());
	}
};

MESHPARTITIONEDITOR_API TArray<MeshPartition::FSectionDescriptor> GenerateSectionDescriptorsFromPipeline(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const FModifierGroup& InModifierGroup, const UWorld* InWorld);

struct FModifierGrouping
{
	// NOTE: this struct is copy-on-write so it is thread-safe after construction
	// (and in general won't be deallocated as long as you hold a TSharedPtr to the parent MeshPartition::FCachedDescriptors struct)

public:
	FModifierGrouping(const MeshPartition::FCompiledSectionBuildVariant& InBuildVariant, const UMeshPartitionDefinition& InDefinition, const MeshPartition::FModifierGroup& AllModifiersGroupSorted, const UWorld* InWorld);

private:
	FName BuildVariantName;

	// final section descriptors for this build variant
	TArray<MeshPartition::FSectionDescriptor> SectionDescriptors;

private:

public:
	TConstArrayView<MeshPartition::FSectionDescriptor> GetSectionDescriptors() const { return SectionDescriptors; }

	FName GetBuildVariantName() const { return BuildVariantName; }
};

// stores all of the descriptors relevant to a specific AMeshPartition actor, as well as the FModifierGrouping for each build variant
struct FCachedDescriptors
{
	// NOTE: this struct is copy-on-write so it is thread-safe after construction (as long as you hold a TSharedPtr to it)
	friend struct FModifierDescriptorCache;

public:
	FCachedDescriptors(const AMeshPartition* InMeshPartition, TConstArrayView<MeshPartition::FModifierDesc> InAllModifiersSorted, TArray<FCompiledSectionDescriptor>&& InCompiledSections);

private:
	// actor GUID of the mesh partition actor
	FGuid MeshPartitionGUID;

	// object path of the mesh partition actor
	TSoftObjectPtr<const AMeshPartition> MeshPartitionActor;

	// group containing all existing modifiers (including both base and non-base modifiers)
	MeshPartition::FModifierGroup AllModifiersGroup;

	// all existing compiled section descriptors
	TArray<FCompiledSectionDescriptor> CompiledSections;

	// section descriptors for each build variant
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

	TConstArrayView<MeshPartition::FSectionDescriptor> GetSectionDescriptors(const FName& InBuildVariantName) const
	{
		if (const MeshPartition::FModifierGrouping* CachedBuildVariant = BuildVariants.Find(InBuildVariantName))
		{
			return CachedBuildVariant->GetSectionDescriptors();
		}
		// no entry, return empty array
		return {};
	}

	const FSoftObjectPath& GetMeshPartitionPath() const
	{
		return MeshPartitionActor.GetUniqueID();
	}

	const FGuid& GetMeshPartitionGUID() const
	{
		return MeshPartitionGUID;
	}

	const AMeshPartition* GetMeshPartitionActor() const
	{
		return MeshPartitionActor.Get();
	}

	void ForAllBuildVariants(TFunctionRef<bool(const MeshPartition::FModifierGrouping&)> InFunc) const;
};

struct FModifierDescriptorCache
{
public:
	// Rebuilds cache entry for every AMeshPartition in the world from its actor descriptors, dropping entries with no modifier descriptors.
	// Entries for mesh partitions outside the world are left alone, as they may be in use by other worlds. Optionally reports the guids found.
	void UpdateCacheForAllMeshPartitionsInWorld(UWorld* World, TArray<FGuid>* OutAllMeshPartitionGuidsInWorld = nullptr);

	TSharedPtr<MeshPartition::FCachedDescriptors> GetCachedDescriptors(const AMeshPartition* MeshPartition);
	TSharedPtr<MeshPartition::FCachedDescriptors> GetCachedDescriptorsByPath(FSoftObjectPath MeshPartitionPath);

	void ForAllCachedDescriptors(TFunctionRef<bool(const FSoftObjectPath&, const TSharedPtr<MeshPartition::FCachedDescriptors>&)> InFunc) const;

private:
	// mapping storing the cached descriptors for each mega mesh actor, keyed by its editor path
	TMap<FSoftObjectPath, TSharedPtr<MeshPartition::FCachedDescriptors>> CachedDescriptors;
};
} // namespace UE::MeshPartition

