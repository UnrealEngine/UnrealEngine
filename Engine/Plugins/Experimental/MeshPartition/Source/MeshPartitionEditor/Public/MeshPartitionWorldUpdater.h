// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionDescriptorCache.h"

namespace UE::MeshPartition
{
	struct FMeshPartitionUpdater;

	// what is the state of the prebuilt compiled sections for a group
	struct FCompiledSectionStatus
	{
		bool bChecked : 1 = false;				// status has been determined
		bool bIsPlaceholder : 1 = false;		// is a PIE placeholder
		bool bNonTargetVariant : 1 = false;		// corresponds to a build variant that is not a target of this updater
		bool bMismatchedModifiers : 1 = false;	// modifier set hash does not match any target group (set hash is derived from the modifier paths)
		bool bPackageHashMatches : 1 = false;	// package hash matches
		bool bClassHashMatches : 1 = false;  	// class hash matches
		bool bCannotFindFile : 1 = false;		// cannot find the compiled section file (asset registry does not know about it)
		bool bIsDuplicate : 1 = false;			// is a duplicate of another compiled section (and this one should not be used)
		bool bReuse : 1 = false;				// compiled section should be reused, because it is the best up-to-date compiled section for a target group

		FString ToString() const;
		FString GetDetailsString(int32 CompiledSectionIndex, const FMeshPartitionUpdater& MeshPartitionUpdater, IAssetRegistry& AssetRegistry) const;
	};

	// This structure reflects the status of compiled sections on disk (registered in the asset registry), with respect to the desired set of groups in a CachedBuildVariant.
	struct FBuildVariantUpdater
	{
		friend struct FMeshPartitionUpdater;

	public:
		FBuildVariantUpdater(const FGuid& InBuildKey, const UMeshPartitionDefinition& InMeshPartitionDefinition, const MeshPartition::FModifierGrouping& InTargetModifierGrouping, TSharedPtr<MeshPartition::FCachedDescriptors> InAllMeshPartitionDescriptors, IAssetRegistry& InAssetRegistry);

	private:
		// partial BuildInfo for this build variant (used to initialize PIE placeholders, and also stores info like BuildVariantName)
		FCompiledSectionBuildInfo BuildInfo;

		// this TSharedPtr keeps the CachedBuildVariant from being deallocated
		TSharedPtr<MeshPartition::FCachedDescriptors> AllMeshPartitionDescriptors;

		// the set of groups for a build variant
		const MeshPartition::FModifierGrouping& TargetGrouping;

		// mapping from modifier set hash to target group (index into TargetGrouping)
		TMap<FGuid, int32> ModifierSetHashToTargetGroupIndex;

		// This array is 1:1 with the array of groups in TargetGrouping, and provides the best reusable compiled section for each group (or -1 if there is none)
		TArray<int32> BestReusableCompiledSectionIndexForGroup;

		// The set of base modifiers that are not currently represented within an up to date compiled section
		TMap<FSoftObjectPath, MeshPartition::FModifierDesc> BaseModifiersNeedingCreation;

	public:
		// Returns the target group index for the group with the specified modifier set hash.  Returns -1 if no matching target group is found.
		int32 GetTargetGroupIndexFromModifierSetHash(const FGuid& ModifierSetHash) const { return ModifierSetHashToTargetGroupIndex.FindRef(ModifierSetHash, -1); }
		TConstArrayView<MeshPartition::FModifierGroup> GetTargetModifierGroups() const { return TargetGrouping.GetModifierGroups(); }

		FName GetBuildVariantName() const { return BuildInfo.BuildVariantName; }
		const MeshPartition::FModifierGrouping& GetTargetGrouping() const { return TargetGrouping; }
		const FCompiledSectionBuildInfo& GetBuildInfo() const { return BuildInfo; }
		const FSoftObjectPath& GetMeshPartitionPath() const { return BuildInfo.MegaMeshPath; }

		int32 GetReusableCompiledSectionForGroup(int32 GroupIndex, const FMeshPartitionUpdater& MeshPartitionUpdater) const;

		const TMap<FSoftObjectPath, MeshPartition::FModifierDesc>& GetBaseModifiersNeedingCreation() const { return BaseModifiersNeedingCreation; }
	};

	// captures the current state of a single mesh partition build variant, and manages what needs to be done to bring it up to date
	struct FMeshPartitionUpdater
	{
		// this shared ptr keeps the MeshPartition::FCachedDescriptors and all sub-structures (including the CompiledSections array) alive until we are done with our operation
		TSharedPtr<MeshPartition::FCachedDescriptors> AllCachedDescriptors;

		// the set of existing compiled sections for our mesh partition (across ALL build variants) - this points into the array inside AllCachedDescriptors
		TConstArrayView<FCompiledSectionDescriptor> CompiledSections;

		// Status of each compiled section (array is 1:1 with CompiledSections above)
		TArray<MeshPartition::FCompiledSectionStatus> CompiledSectionStatus;

		// Updater for each build variant, indexed by build variant name
		TMap<FName, FBuildVariantUpdater> BuildVariantUpdaters;

		// Maps a compiled section actor guid to its index in the CompiledSections array
		TMap<FGuid, int32> ActorGuidToCompiledSectionIndex;

		// stats for what was updated (NOTE that if this updater is used on multiple copies of the world, i.e. during multi-head PIE, then these stats are aggregated)
		mutable int32 RemovedOutOfDate = 0;						// compiled sections removed for being out of date
		mutable int32 RemovedNonTargetBuildVariant = 0;			// compiled sections removed for not being part of a target build variant
		mutable int32 ReusedCompiledSections = 0;				// existing compiled sections that were re-used
		mutable int32 AddedPlaceholderCompiledSections = 0;		// placeholder compiled sections created
		mutable int32 RemovedUnknown = 0;						// compiled sections removed because they did not correspond to any compiled section tracked in this updater (unexpected state)

	public:
		FMeshPartitionUpdater(const FGuid& InBuildKey, const UMeshPartitionDefinition& InMeshPartitionDefinition, TSharedPtr<MeshPartition::FCachedDescriptors> InMeshPartitionAllCachedDescriptors, TConstArrayView<FName> InTargetBuildVariantNames, IAssetRegistry& InAssetRegistry);
		const FBuildVariantUpdater* GetBuildVariantUpdater(const FName& BuildVariantName) const { return BuildVariantUpdaters.Find(BuildVariantName); }
		void ForAllBuildVariants(TFunctionRef<bool(const MeshPartition::FBuildVariantUpdater&)> InFunc) const;

		const FCompiledSectionStatus* GetCompiledSectionStatus(int32 CompiledSectionIndex) const;
		const FCompiledSectionStatus* GetCompiledSectionStatus(const ACompiledSection* CompiledSection) const;
	};

	// captures the current state of all mesh partitions in a world, and manages what needs to be done to bring the world up to date
	struct FMeshPartitionWorldUpdater
	{
		enum EUpdateMode
		{
			ForPIE,			// will query mesh partitions and build variants necessary for PIE
			ForCook,		// query all mesh partitions across all configured build variants - for cook, will issue warnings if compiled sections are not up to date
			ForCompile,		// query all mesh partitions across all configured build variants - for compile
		};

	private:
		EUpdateMode UpdateMode;
		FGuid BuildKey;

		// Updater for each mesh partition in the world, indexed by mesh partition guid
		TMap<FGuid, FMeshPartitionUpdater> MeshPartitionUpdaters;

		// record the world that placeholders were added to, so we can remove them afterwards
		TWeakObjectPtr<UWorld> PlaceholdersAddedToWorld;

	public:
		// construct world updater for the specified world
		FMeshPartitionWorldUpdater(UWorld* InWorld, EUpdateMode InUpdateMode);

		EUpdateMode GetUpdateMode() const { return UpdateMode; }
		const FGuid& GetBuildKey() const { return BuildKey; }

		int32 CreatePlaceholderActors(UWorld* InTargetWorld);
		int32 RemovePlaceholderActors();

		const FMeshPartitionUpdater* GetMeshPartitionUpdaterFor(const ACompiledSection* CompiledSection) const;
		const FCompiledSectionStatus* GetCompiledSectionStatus(const ACompiledSection* CompiledSection) const;

		void ReportStats() const;
	};
} // namespace UE::MeshPartition