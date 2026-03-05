// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionWorldUpdater.h"
#include "EngineUtils.h"
#include "MeshPartitionEditorModule.h" // LogMegaMeshEditor
#include "MeshPartitionDependencyContext.h"
#include "MeshPartitionEditorSubsystem.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Editor/EditorEngine.h"
#include "MeshPartitionEditorUtils.h"

#define LOCTEXT_NAMESPACE "FMeshPartitionWorldUpdater"

extern UNREALED_API UEditorEngine* GEditor;

namespace UE::MeshPartition
{
	FMeshPartitionWorldUpdater::FMeshPartitionWorldUpdater(UWorld* InWorld, EUpdateMode InUpdateMode)
	{
		// create a unique build key to identify placeholders created
		UpdateMode = InUpdateMode;
		BuildKey = FGuid::NewGuid();

		// we will need the asset registry to check the up-to-date status of compiled sections (we will force completion of any relevant pending scans before checking)
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry* AssetRegistry = &AssetRegistryModule.Get();
		check(AssetRegistry);

		MeshPartition::FModifierDescriptorCache* DescriptorCache = UMeshPartitionEditorSubsystem::GetDescriptorCache();
		check(DescriptorCache);

		// in editor worlds, update the descriptor cache immediately
		if (InWorld->IsEditorWorld())
		{
			DescriptorCache->UpdateCacheForAllMegaMeshesInWorld(InWorld);
		}
		else
		{
			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Constructing FMeshPartitionWorldUpdater on a non-editor world - this relies on previously cached descriptor data"));
		}

		// create an FMeshPartitionUpdater for each of the mesh partitions in the editor world
		for (AMeshPartition* MeshPartition : TActorRange<AMeshPartition>(InWorld))
		{
			if (MeshPartition)
			{
				const FGuid& MeshPartitionGUID = MeshPartition->GetActorGuid();

				const UMeshPartitionDefinition* MPDefinition = MeshPartition->GetMeshPartitionDefinition();
				if (MPDefinition == nullptr)
				{
					UE_LOG(LogMegaMeshEditor, Verbose, TEXT("No Mesh Partition Definition provided for %s (%.6s), using default settings."), *MeshPartition->GetActorNameOrLabel(), *MeshPartitionGUID.ToString());
					MPDefinition = UMeshPartitionDefinition::StaticClass()->GetDefaultObject<UMeshPartitionDefinition>();
				}
				check(MPDefinition);

				TSharedPtr<MeshPartition::FCachedDescriptors> MeshPartitionAllCachedDescriptors = DescriptorCache->GetCachedDescriptors(MeshPartition);
				if (!MeshPartitionAllCachedDescriptors.IsValid())
				{
					UE_LOG(LogMegaMeshEditor, Verbose, TEXT("Ran without descriptors cached for MeshPartition '%s', attempting to update the cache in the current world"), *MeshPartition->GetActorNameOrLabel());
					DescriptorCache->UpdateCacheForAllMegaMeshesInWorld(InWorld);
					MeshPartitionAllCachedDescriptors = DescriptorCache->GetCachedDescriptors(MeshPartition);
					check(MeshPartitionAllCachedDescriptors.IsValid());
				}
				check(MeshPartitionAllCachedDescriptors->GetMegaMeshGUID() == MeshPartition->GetActorGuid());

				TArray<FName> BuildVariantNames;
				switch (UpdateMode)
				{
					case EUpdateMode::ForPIE:
						{
							// in PIE, process variants for the preview platform only
							FName PreviewPlatformName;
							ITargetPlatform* PreviewTargetPlatform = UE::MeshPartition::EditorUtils::GetPreviewPlatform(PreviewPlatformName);
							BuildVariantNames = MPDefinition->GetCompiledSectionBuildVariantNamesForCurrentEditorPreview(PreviewPlatformName, PreviewTargetPlatform);
						}
						break;
					case EUpdateMode::ForCompile:
						// when compiling, process all build variants
						BuildVariantNames = MPDefinition->GetAllCompiledSectionBuildVariantNames();
						break;
					case EUpdateMode::ForCook:
						{
							// when cooking, prepare build variants for all target platforms
							TArray<ITargetPlatform*> TargetPlatforms = GetTargetPlatformManager()->GetActiveTargetPlatforms();
							BuildVariantNames = MPDefinition->GetCompiledSectionBuildVariantNamesForPlatforms(TargetPlatforms);
						}
						break;
				}
				check(!BuildVariantNames.IsEmpty());

				// add an entry for this mesh partition
				FMeshPartitionUpdater& MeshPartitionUpdater = MeshPartitionUpdaters.Add(
					MeshPartitionGUID,
					FMeshPartitionUpdater(BuildKey, *MPDefinition, MeshPartitionAllCachedDescriptors, TConstArrayView<FName>(BuildVariantNames), *AssetRegistry));

				// in PIE, we create placeholders for any missing bases.  In cook, we just warn that they are missing.
				if (UpdateMode == EUpdateMode::ForCook)
				{
					MeshPartitionUpdater.ForAllBuildVariants([](const FBuildVariantUpdater& BuildVariantUpdater)
						{
							if (BuildVariantUpdater.GetBaseModifiersNeedingCreation().Num() > 0)
							{
								UE_LOG(LogMegaMeshEditor, Warning, TEXT("Mesh Partition '%s' BuildVariant:%s is missing compiled sections for %d base modifiers.  Cooked builds will not show these missing regions until the compiled sections are built."),
									*BuildVariantUpdater.GetMeshPartitionPath().ToString(),
									*BuildVariantUpdater.GetBuildVariantName().ToString(),
									BuildVariantUpdater.GetBaseModifiersNeedingCreation().Num());
							}
							return true;
						});
				}
			}
		}
	}

	FMeshPartitionUpdater::FMeshPartitionUpdater(const FGuid& InBuildKey, const UMeshPartitionDefinition& InMeshPartitionDefinition, TSharedPtr<MeshPartition::FCachedDescriptors> InMeshPartitionAllCachedDescriptors, TConstArrayView<FName> InTargetBuildVariantNames, IAssetRegistry& InAssetRegistry)
		: AllCachedDescriptors(InMeshPartitionAllCachedDescriptors)
	{
		check(AllCachedDescriptors.IsValid());

		// create an FBuildVariantUpdater for each of the target build variants in the mesh partition
		for (const FName& TargetBuildVariantName : InTargetBuildVariantNames)
		{
			const MeshPartition::FModifierGrouping* TargetGrouping = AllCachedDescriptors->GetCachedBuildVariant(TargetBuildVariantName);
			if (!TargetGrouping)
			{
				UE_LOG(LogMegaMeshEditor, Error, TEXT("Could not find build variant '%s' in the cached descriptors, this may result in incorrect behaviors in MeshPartition"), *TargetBuildVariantName.ToString());
			}
			else
			{
				check(TargetGrouping->GetBuildVariantName() == TargetBuildVariantName);
				BuildVariantUpdaters.Emplace(TargetBuildVariantName, FBuildVariantUpdater(InBuildKey, InMeshPartitionDefinition, *TargetGrouping, AllCachedDescriptors, InAssetRegistry));
			}
		}

		// grab the compiled section descriptor array, initialize the corresponding status array with default state, and initialize the lookup table for compiled sections
		CompiledSections = AllCachedDescriptors->GetCompiledSections();
		CompiledSectionStatus.Init(MeshPartition::FCompiledSectionStatus(), CompiledSections.Num());
		for (int32 CompiledSectionIndex = 0; CompiledSectionIndex < CompiledSections.Num(); CompiledSectionIndex++)
		{
			const FCompiledSectionDescriptor& CompiledSectionDesc = CompiledSections[CompiledSectionIndex];
			ActorGuidToCompiledSectionIndex.Add(CompiledSectionDesc.ActorDescGuid, CompiledSectionIndex);
		}

		// let's build the correspondence between the target groups (what we want)
		// and the compiled sections (what we have), and check the up to date status.
		// 
		// For a compiled section to be an up-to-date match for a target group, we require:
		// 1) same mesh partition, (GUID, path, definition, build variant)
		// 2) same set of modifiers (modifier set hash, which is the hash of the modifier paths)
		// 3) same BuildVariantHash - settings on the definition and build variant have not changed
		// 4) package hash and class hashes are up to date - the content and code used to build the compiled section have not changed
		// 
		// we must also check for duplicates, and ensure we have at most one up to date compiled section per group
		// 

		// iterate the compiled sections, looking for any that match a target group on our build variants (and then update the compiled section status appropriately)
		for (int32 CompiledSectionIndex = 0; CompiledSectionIndex < CompiledSections.Num(); CompiledSectionIndex++)
		{
			const FCompiledSectionDescriptor& CompiledSection = CompiledSections[CompiledSectionIndex];
			MeshPartition::FCompiledSectionStatus& Status = CompiledSectionStatus[CompiledSectionIndex];

			check(!Status.bChecked);
			Status.bChecked = true;

			// ignore placeholders -- they shouldn't be considered a properly built compiled section.
			// we don't serialize placeholder status into the build info, but we can deduce it from an unset modifier set hash
			const MeshPartition::FCompiledSectionBuildInfo& BuildInfo = CompiledSection.Info;
			if (!BuildInfo.ModifierSetHash.IsValid())
			{
				Status.bIsPlaceholder = true;
				continue;
			}

			// find the corresponding build variant updater
			FBuildVariantUpdater* BuildVariantUpdater = BuildVariantUpdaters.Find(BuildInfo.BuildVariantName);
			if (BuildVariantUpdater == nullptr)
			{
				Status.bNonTargetVariant = true;
				continue;
			}

			// figure out which group this compiled section maps to, by looking up its modifier set hash
			int32 GroupIndex = BuildVariantUpdater->GetTargetGroupIndexFromModifierSetHash(BuildInfo.ModifierSetHash);
			if (GroupIndex < 0)
			{
				Status.bMismatchedModifiers = true;
				continue;
			}

			Status.bPackageHashMatches = UE::MeshPartition::EditorUtils::PackageHashIsUpToDate(BuildInfo, InAssetRegistry);
			Status.bClassHashMatches = UE::MeshPartition::EditorUtils::ClassHashIsUpToDate(BuildInfo);

			const MeshPartition::FModifierGroup& ModifierGroup = BuildVariantUpdater->GetTargetModifierGroups()[GroupIndex];

			// double check that the modifier paths match exactly, because even 128 bit hashes might collide
			check(ModifierGroup.BaseDescs().Num() == BuildInfo.BaseModifierPaths.Num());
			for (int32 BaseModifierIndex = 0; BaseModifierIndex < ModifierGroup.BaseDescs().Num(); BaseModifierIndex++)
			{
				check(ModifierGroup.BaseDescs()[BaseModifierIndex].ModifierPath == BuildInfo.BaseModifierPaths[BaseModifierIndex]);
			}

			// TODO: this shouldn't be necessary -- ideally we should ensure ActorDesc is up to date before caching the descriptors...
			// (currently after deleting a compiled section, the ActorDescs stick around for a while...)
			// for now we double check if compiled sections were deleted
			bool bStillExists = InAssetRegistry.GetAssetByObjectPath(CompiledSection.ActorPath).IsValid();
			if (!bStillExists)
			{
				Status.bCannotFindFile = true;
				continue;
			}

			const bool bUpToDate = bStillExists && Status.bPackageHashMatches && Status.bClassHashMatches;
			if (bUpToDate)
			{
				// check if there is a duplicate compiled section for the same group
				int32& BestCompiledSectionIndex = BuildVariantUpdater->BestReusableCompiledSectionIndexForGroup[GroupIndex];
				if (BestCompiledSectionIndex < 0)
				{
					// no previous best compiled section, use this one
					BestCompiledSectionIndex = CompiledSectionIndex;
					Status.bIsDuplicate = false;
				}
				else
				{
					// there is a previous best -- determine which one to use
					MeshPartition::FCompiledSectionStatus& PrevBestCompiledSectionStatus = CompiledSectionStatus[BestCompiledSectionIndex];
					check(PrevBestCompiledSectionStatus.bChecked && PrevBestCompiledSectionStatus.bReuse);

					// we just use an arbitrary deterministic method to determine which one to keep
					if (CompiledSections[BestCompiledSectionIndex].ActorDescGuid < CompiledSection.ActorDescGuid)
					{
						// use the previous best -- this one is a duplicate (and should not be reused)
						Status.bIsDuplicate = true;
					}
					else
					{
						// use this one -- set previous best to be a duplicate
						PrevBestCompiledSectionStatus.bIsDuplicate = true;
						PrevBestCompiledSectionStatus.bReuse = false;
						BestCompiledSectionIndex = CompiledSectionIndex;
					}
				}
				Status.bReuse = bUpToDate && !Status.bIsDuplicate;
			}
		}

		// Build the BaseModifiersNeedingCreation array
		for (auto& Pair : BuildVariantUpdaters)
		{
			FBuildVariantUpdater& BuildVariantUpdater = Pair.Value;
			for (int GroupIndex = 0; GroupIndex < BuildVariantUpdater.GetTargetModifierGroups().Num(); GroupIndex++)
			{
				bool bExistsReuse = true;

				int32 CompiledSectionIndex = BuildVariantUpdater.BestReusableCompiledSectionIndexForGroup[GroupIndex];
				if (CompiledSectionIndex < 0)
				{
					// this group does not have a reusable compiled section, and needs to be created.
					// add all of the target group's base modifiers to the list of those needing to be created
					const MeshPartition::FModifierGroup& ModifierGroup = BuildVariantUpdater.GetTargetModifierGroups()[GroupIndex];
					for (const MeshPartition::FModifierDesc& ModifierDesc : ModifierGroup.BaseDescs())
					{
						BuildVariantUpdater.BaseModifiersNeedingCreation.Add(ModifierDesc.ModifierPath, ModifierDesc);
					}
				}
				else
				{
					// sanity check
					MeshPartition::FCompiledSectionStatus& Status = CompiledSectionStatus[CompiledSectionIndex];
					check(Status.bChecked && Status.bReuse);
				}
			}
		}
	}

	FBuildVariantUpdater::FBuildVariantUpdater(	const FGuid& InBuildKey, const UMeshPartitionDefinition& InMeshPartitionDefinition, const MeshPartition::FModifierGrouping& InTargetGrouping, TSharedPtr<MeshPartition::FCachedDescriptors> InAllMeshPartitionDescriptors, IAssetRegistry& InAssetRegistry)
		: AllMeshPartitionDescriptors(InAllMeshPartitionDescriptors)
		, TargetGrouping(InTargetGrouping)
	{
		using namespace EditorUtils;

		check(&TargetGrouping != nullptr);
		check(&InMeshPartitionDefinition != nullptr);
		check(AllMeshPartitionDescriptors.IsValid());

		// construct the BuildInfo
		{
			BuildInfo.BuildKey = InBuildKey;
			BuildInfo.SetMegaMeshDefinition(&InMeshPartitionDefinition);
			BuildInfo.MegaMeshGUID = InAllMeshPartitionDescriptors->GetMegaMeshGUID();
			BuildInfo.BuildVariantName = InTargetGrouping.GetBuildVariantName();
			{	// hash the build variant
				FDependencyHash DepdendencyHash;
				InMeshPartitionDefinition.GatherDependencies(DepdendencyHash, BuildInfo.BuildVariantName);
				BuildInfo.BuildVariantHash = DepdendencyHash.GetDependentDataHash();
			}
			// Note: get the path from the descriptor ref, because it will be the original path (not the PIE temporary path)
			BuildInfo.MegaMeshPath = InAllMeshPartitionDescriptors->GetMegaMeshPath();
		}

		// Note: this includes compiled sections that are not for our specific build variant
		TConstArrayView<FCompiledSectionDescriptor> AllExistingCompiledSections = InAllMeshPartitionDescriptors->GetCompiledSections();

		if (InAssetRegistry.IsGathering())
		{
			UE_LOG(LogMegaMeshEditor, Log, TEXT("AssetRegistry is not complete, forcing synchronous scan of the MegaMesh related assets"));

			// force the AssetRegistry to complete scanning on the packages we care about
			TArray<FName> PackageNamesToQuery;
			for (const FCompiledSectionDescriptor& ExistingCompiledSection : AllExistingCompiledSections)
			{
				PackageNamesToQuery.Add(ExistingCompiledSection.ActorPath.GetLongPackageFName());
				PackageNamesToQuery.Append(ExistingCompiledSection.Info.PackageDependencies);
			}

			// convert package names to file paths
			TArray<FString> PackageFilePathsToQuery;
			for (FName PackageName : PackageNamesToQuery)
			{
				FString PackageFilename;
				if (FPackageName::DoesPackageExist(PackageName.ToString(), &PackageFilename))
				{
					PackageFilePathsToQuery.Add(PackageFilename);
				}
			}

			// ask asset registry to complete scanning the packages
			InAssetRegistry.ScanFilesSynchronous(PackageFilePathsToQuery);
		}

		TConstArrayView<MeshPartition::FModifierGroup> TargetModifierGroups = InTargetGrouping.GetModifierGroups();

		// init all groups to have no corresponding compiled section (we will determine the mapping later in the MeshPartition updater)
		BestReusableCompiledSectionIndexForGroup.Init(-1, TargetModifierGroups.Num());

		// build the ModifierSetHashToTargetGroupIndex
		for (int GroupIndex = 0; GroupIndex < TargetModifierGroups.Num(); GroupIndex++)
		{
			const MeshPartition::FModifierGroup& ModifierGroup = TargetModifierGroups[GroupIndex];
			FGuid ModifierSetHash = ModifierGroup.ComputeModifierSetHash();
			ModifierSetHashToTargetGroupIndex.Add(ModifierSetHash, GroupIndex);
		}
	}


	int32 FBuildVariantUpdater::GetReusableCompiledSectionForGroup(int32 GroupIndex, const FMeshPartitionUpdater& MeshPartitionUpdater) const
	{
		int32 CompiledSectionIndex = BestReusableCompiledSectionIndexForGroup[GroupIndex];
		if (const FCompiledSectionStatus* Status = MeshPartitionUpdater.GetCompiledSectionStatus(CompiledSectionIndex))
		{
			ensure(Status->bChecked); // should have been classified by now
			ensure(Status->bReuse);
			// this group has a reusable compiled section
			return CompiledSectionIndex;
		}
		return -1;
	}

	int32 FMeshPartitionWorldUpdater::CreatePlaceholderActors(UWorld* InTargetWorld)
	{
		check(UpdateMode == EUpdateMode::ForPIE);

		int32 PlaceholdersCreated = 0;
		for (TPair<FGuid, FMeshPartitionUpdater>& Pair : MeshPartitionUpdaters)
		{
			FMeshPartitionUpdater& MeshPartitionUpdater = Pair.Value;
			MeshPartitionUpdater.ForAllBuildVariants([InTargetWorld, &MeshPartitionUpdater, &PlaceholdersCreated](const FBuildVariantUpdater& BuildVariantUpdater)
			{
				TConstArrayView<MeshPartition::FModifierGroup> ModifierGroups = BuildVariantUpdater.GetTargetGrouping().GetModifierGroups();
				for (int32 GroupIndex = 0; GroupIndex < ModifierGroups.Num(); GroupIndex++)
				{
					int32 CompiledSectionIndex = BuildVariantUpdater.GetReusableCompiledSectionForGroup(GroupIndex, MeshPartitionUpdater);
					if (CompiledSectionIndex >= 0)
					{
						continue; // no need to create a placeholder compiled section if there this group already has a reuseable one
					}

					// insert a placeholder for this modifier group!
					const MeshPartition::FModifierGroup& ModifierGroup = ModifierGroups[GroupIndex];
					const MeshPartition::UMeshPartitionDefinition* Definition = BuildVariantUpdater.GetBuildInfo().GetMegaMeshDefinition();
					const MeshPartition::FCompiledSectionBuildVariant& BuildVariant = Definition->GetCompiledSectionBuildVariantByName(BuildVariantUpdater.GetBuildVariantName());

					// Build the bases list from the modifier paths
					FCompiledSectionBuildInfo BuildInfo = BuildVariantUpdater.GetBuildInfo();
					BuildInfo.BaseModifierPaths.Empty();
					Algo::Transform(ModifierGroup.BaseDescs(), BuildInfo.BaseModifierPaths, [](const MeshPartition::FModifierDesc& BaseDescriptor)
						{
							// the path is taken from the editor world, so it should not need any massaging (unlike PIE world paths)
							return BaseDescriptor.ModifierPath;
						});

					// Note: We don't fill out ModifiersSetHash because we don't have the full set of non-base modifiers
					// (The placeholder builder will find them when it loads everything)
					FString BaseName = TEXT("CompiledSection_") + BuildVariant.Name.ToString() + TEXT("_PIE");
					FName UniqueName = MakeUniqueObjectName(InTargetWorld, UStaticMesh::StaticClass(), FName(BaseName), EUniqueObjectNameOptions::UniversallyUnique);

					FActorSpawnParameters Params;
					Params.Name = UniqueName;
					// Params.Owner = MeshPartitionActor; // TODO: we could parent to the main actor, but we would have to search for it first
					Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
					Params.bNoFail = true;
					Params.ObjectFlags = RF_NoFlags;		// non transational (does not interact with undo/redo)

					MeshPartition::ACompiledSection* Placeholder = InTargetWorld->SpawnActor<MeshPartition::ACompiledSection>(MeshPartition::ACompiledSection::StaticClass(), FTransform::Identity, Params);
					if (Placeholder->GetRootComponent())
					{
						Placeholder->GetRootComponent()->SetMobility(EComponentMobility::Static);
					}
					Placeholder->SetBuildInfo(BuildInfo);
					Placeholder->SetIsPlaceholder(true);
					Placeholder->SetActorLabel(BaseName);

					// build the estimated streaming bounds by unioning each base descriptor's bounds
					FBox EstimatedStreamingBounds(ForceInit);
					{
						for (const FModifierDesc& Desc : ModifierGroup.BaseDescs())
						{
							EstimatedStreamingBounds += Desc.Bounds;
						}
						// apply some wiggle room for non-base modifiers -- this can be wildly off though..
						EstimatedStreamingBounds = EstimatedStreamingBounds.ExpandBy(EstimatedStreamingBounds.GetExtent() * 0.1);
					}
					Placeholder->SetPlaceholderStreamingBounds(EstimatedStreamingBounds);

					UE_LOG(LogMegaMeshEditor, Verbose, TEXT("    ADDED Placeholder %.6s (%p %s) (for %d bases)"), *Placeholder->GetActorGuid().ToString(), Placeholder, *Placeholder->GetActorNameOrLabel(), Placeholder->GetBuildInfo().BaseModifierPaths.Num());
					PlaceholdersCreated++;
					MeshPartitionUpdater.AddedPlaceholderCompiledSections++;
				}
				return true; // continue iterating build variants
			});
		}
		PlaceholdersAddedToWorld = InTargetWorld;
		return PlaceholdersCreated;
	}

	int32 FMeshPartitionWorldUpdater::RemovePlaceholderActors()
	{
		check(UpdateMode == EUpdateMode::ForPIE);

		int32 PlaceholdersRemoved = 0;
		if (UWorld* World = PlaceholdersAddedToWorld.Get())
		{
			for (TActorIterator<MeshPartition::ACompiledSection> It(World); It; ++It)
			{
				MeshPartition::ACompiledSection* CompiledSection = *It;
				if (CompiledSection)
				{
					if (CompiledSection->IsPlaceholder())
					{
						CompiledSection->Destroy();
						PlaceholdersRemoved++;
					}
				}
			}
		}
		PlaceholdersAddedToWorld = nullptr;
		return PlaceholdersRemoved;
	}

	void FMeshPartitionUpdater::ForAllBuildVariants(TFunctionRef<bool(const MeshPartition::FBuildVariantUpdater&)> InFunc) const
	{
		for (const TPair<FName, FBuildVariantUpdater>& Pair : BuildVariantUpdaters)
		{
			const FBuildVariantUpdater& BuildVariantUpdater = Pair.Value;
			if (!InFunc(BuildVariantUpdater))
			{
				return;
			}
		}
	}

	const FCompiledSectionStatus* FMeshPartitionUpdater::GetCompiledSectionStatus(int32 CompiledSectionIndex) const
	{
		if (CompiledSectionStatus.IsValidIndex(CompiledSectionIndex))
		{
			return &CompiledSectionStatus[CompiledSectionIndex];
		}
		return nullptr;
	}

	const FCompiledSectionStatus* FMeshPartitionUpdater::GetCompiledSectionStatus(const ACompiledSection* CompiledSection) const
	{
		int32 CompiledSectionIndex = ActorGuidToCompiledSectionIndex.FindRef(CompiledSection->GetActorGuid(), -1);
		if (CompiledSectionIndex >= 0)
		{
			return &CompiledSectionStatus[CompiledSectionIndex];
		}
		return nullptr;
	}

	const FMeshPartitionUpdater* FMeshPartitionWorldUpdater::GetMeshPartitionUpdaterFor(const ACompiledSection* CompiledSection) const
	{
		check(CompiledSection);
		return MeshPartitionUpdaters.Find(CompiledSection->GetBuildInfo().MegaMeshGUID);
	}

	const FCompiledSectionStatus* FMeshPartitionWorldUpdater::GetCompiledSectionStatus(const ACompiledSection* CompiledSection) const
	{
		if (const FMeshPartitionUpdater* MeshPartitionUpdater = GetMeshPartitionUpdaterFor(CompiledSection))
		{
			return MeshPartitionUpdater->GetCompiledSectionStatus(CompiledSection);
		}
		return nullptr;
	}

	void FMeshPartitionWorldUpdater::ReportStats() const
	{
		for (const TPair<FGuid, FMeshPartitionUpdater>& Pair : MeshPartitionUpdaters)
		{
			const FMeshPartitionUpdater& MeshPartitionUpdater = Pair.Value;

			UE_LOG(LogMegaMeshEditor, Verbose, TEXT("  -- MeshPartition '%s' : %d out of date, %d non-target build variant, %d reused, %d placeholders created"),
				*MeshPartitionUpdater.AllCachedDescriptors->GetMegaMeshPath().ToString(),
				MeshPartitionUpdater.RemovedOutOfDate,
				MeshPartitionUpdater.RemovedNonTargetBuildVariant,
				MeshPartitionUpdater.ReusedCompiledSections,
				MeshPartitionUpdater.AddedPlaceholderCompiledSections);
		}
	}
} // namespace UE::MeshPartition
#undef LOCTEXT_NAMESPACE