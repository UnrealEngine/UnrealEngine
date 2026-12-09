// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorBundleGatherer.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "InstallBundleManagerInterface.h"
#include "InstallBundleUtils.h"
#include "Misc/ConfigCacheIni.h"

namespace UE::MountInspector::Private
{

bool MatchesAnyPattern(TConstArrayView<FRegexPattern> Patterns, const FString& Path)
{
	for (const FRegexPattern& Pattern : Patterns)
	{
		if (FRegexMatcher(Pattern, Path).FindNext())
		{
			return true;
		}
	}
	return false;
}

/**
 * Follows the bulk bundle source: the first bundle whose FileRegex matches claims the file. If that bundle's selected subset
 * doesn't match too, the file is excluded and no later bundle gets it. Safe to call off the game thread.
 * The path form differs: this matches the full, normalized path, while the bulk source matches the path its directory
 * iteration returns and the launcher source a manifest relative path. Unanchored patterns give the same result either way,
 * but an anchored pattern with a leading lookahead, such as ^(?!.*ondemand-).*chunk0, sees a different prefix.
 */
FMountInspectorBundleGatherer::FFileOwnership FindOwnership(TConstArrayView<FMountInspectorBundleGatherer::FBundleRule> Rules, const FString& FullPath)
{
	FMountInspectorBundleGatherer::FFileOwnership Ownership;
	for (const FMountInspectorBundleGatherer::FBundleRule& Rule : Rules)
	{
		if (!MatchesAnyPattern(Rule.FilePatterns, FullPath))
		{
			continue;
		}

		if (!Rule.SubsetPatterns.IsSet() || MatchesAnyPattern(*Rule.SubsetPatterns, FullPath))
		{
			Ownership.OwningBundle = Rule.BundleName;
		}
		else
		{
			Ownership.SubsetExcludedBundle = Rule.BundleName;
		}
		break;
	}

	return Ownership;
}

/** Every file needs its owner set first. */
EMountInspectorBundleWarnings GetBundleWarnings(const FMountInspectorContainer& Container)
{
	EMountInspectorBundleWarnings Warnings = EMountInspectorBundleWarnings::None;
	bool bAnyOwned = false;
	bool bAnyUnowned = false;
	// The owner shared by the files a mount needs: the .pak, .utoc and their companions. NAME_None counts as an owner, so a
	// bundled .pak with an unbundled .utoc is split.
	TOptional<FName> MountFilesOwner;

	auto AddFile = [&Warnings, &bAnyOwned, &bAnyUnowned, &MountFilesOwner](FName OwningBundle, FName SubsetExcludedBundle, bool bNeededForMount)
		{
			bAnyOwned |= !OwningBundle.IsNone();
			bAnyUnowned |= OwningBundle.IsNone();

			if (!SubsetExcludedBundle.IsNone())
			{
				Warnings |= EMountInspectorBundleWarnings::SubsetExcluded;
			}

			if (!bNeededForMount)
			{
				return;
			}

			if (!MountFilesOwner.IsSet())
			{
				MountFilesOwner = OwningBundle;
			}
			else if (*MountFilesOwner != OwningBundle)
			{
				Warnings |= EMountInspectorBundleWarnings::SplitPair;
			}
		};

	for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
	{
		const TOptional<FMountInspectorFileEntry>& File = Container.Files[FileTypeIndex];
		if (File.IsSet())
		{
			const EMountInspectorFileType FileType = static_cast<EMountInspectorFileType>(FileTypeIndex);
			AddFile(File->OwningBundle, File->SubsetExcludedBundle, FileType == EMountInspectorFileType::Pak || FileType == EMountInspectorFileType::Utoc);
		}
	}

	for (const FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
	{
		AddFile(CompanionFile.OwningBundle, CompanionFile.SubsetExcludedBundle, /*bNeededForMount*/ !CompanionFile.bEditorOptional);
	}

	if (bAnyOwned && bAnyUnowned)
	{
		Warnings |= EMountInspectorBundleWarnings::Partial;
	}

	return Warnings;
}

} // namespace UE::MountInspector::Private

FMountInspectorBundleGatherer::~FMountInspectorBundleGatherer()
{
	WaitForOwnership();
}

void FMountInspectorBundleGatherer::Gather()
{
	Bundles.Reset();
	bNoBundles = false;

	TSharedPtr<IInstallBundleManager> BundleManager = IInstallBundleManager::GetPlatformInstallBundleManager();
	bBundleManagerAvailable = BundleManager.IsValid() && !BundleManager->IsNullInterface();
	if (!bBundleManagerAvailable)
	{
		return;
	}

	// The subset a bundle uses can depend on the bundle manager, so wait for it before deciding ownership.
	const bool bInitialized = BundleManager->GetInitState() == EInstallBundleManagerInitState::Succeeded;
	if (bInitialized && !Rules.IsValid())
	{
		LoadRules();
	}

	TMap<FName, int32> BundleIndexByName;
	auto FindOrAddBundle = [this, &BundleIndexByName](FName BundleName) -> FMountInspectorBundle&
		{
			int32& BundleIndex = BundleIndexByName.FindOrAdd(BundleName, INDEX_NONE);
			if (BundleIndex == INDEX_NONE)
			{
				BundleIndex = Bundles.Num();
				Bundles.AddDefaulted_GetRef().Name = BundleName;
			}
			return Bundles[BundleIndex];
		};

	if (Rules.IsValid())
	{
		for (const FBundleRule& Rule : *Rules)
		{
			FindOrAddBundle(Rule.BundleName);
		}
	}

	if (bInitialized)
	{
		const TPair<EInstallBundleInstallState, EMountInspectorBundleState> StateMappings[] =
		{
			{ EInstallBundleInstallState::NotInstalled, EMountInspectorBundleState::NotInstalled },
			{ EInstallBundleInstallState::NeedsUpdate, EMountInspectorBundleState::NeedsUpdate },
			{ EInstallBundleInstallState::UpToDate, EMountInspectorBundleState::UpToDate },
		};

		TArray<FName> KnownBundleNames;
		bool bAllStateQueriesSucceeded = true;
		for (const TPair<EInstallBundleInstallState, EMountInspectorBundleState>& StateMapping : StateMappings)
		{
			TArray<FName> BundleNames;
			if (BundleManager->GetAllBundlesWithState(StateMapping.Key, BundleNames) != EInstallBundleResult::OK)
			{
				bAllStateQueriesSucceeded = false;
			}
			else
			{
				for (FName BundleName : BundleNames)
				{
					FindOrAddBundle(BundleName).State = StateMapping.Value;
				}
				KnownBundleNames.Append(BundleNames);
			}
		}

		TArray<FName> MountedBundleNames;
		if (BundleManager->GetAllMountedBundles(MountedBundleNames) == EInstallBundleResult::OK)
		{
			for (FName BundleName : MountedBundleNames)
			{
				FindOrAddBundle(BundleName).bMounted = true;
			}
		}

		TValueOrError<FInstallBundleCombinedInstallState, EInstallBundleResult> InstallState = BundleManager->GetInstallStateSynchronous(KnownBundleNames, /*bAddDependencies*/ false);
		if (InstallState.HasValue())
		{
			for (FName BundleName : InstallState.GetValue().BundlesWithIoStoreOnDemand)
			{
				FindOrAddBundle(BundleName).bIoStoreOnDemand = true;
			}
		}

		for (FMountInspectorBundle& Bundle : Bundles)
		{
			if (TOptional<FInstallBundleProgress> Progress = BundleManager->GetBundleProgress(Bundle.Name))
			{
				Bundle.Progress = Progress->Install_Percent;
			}
		}

		// The rules are loaded by now, so an empty list means the config has no bundles and the manager reports none. A failed
		// query proves nothing, so the bundle UI stays and shows the empty state instead.
		bNoBundles = Bundles.IsEmpty() && bAllStateQueriesSucceeded;
	}

	Bundles.Sort([](const FMountInspectorBundle& A, const FMountInspectorBundle& B)
		{
			return A.Name.LexicalLess(B.Name);
		});
}

void FMountInspectorBundleGatherer::ApplyToSnapshot(FMountInspectorSnapshot& Snapshot)
{
	Snapshot.Bundles = Bundles;

	// Collected before the early returns, or a task that finishes after the manager went away stays ready forever and
	// UpdateBackgroundWork would rebuild on every call.
	CollectOwnership();

	// Rules stay loaded if the manager later goes away, but without a manager the snapshot has no bundle information.
	if (!bBundleManagerAvailable)
	{
		Snapshot.BundleOwnership = EMountInspectorBundleOwnership::NoBundleManager;
		return;
	}

	if (bNoBundles)
	{
		Snapshot.BundleOwnership = EMountInspectorBundleOwnership::NoBundles;
		return;
	}

	if (!Rules.IsValid())
	{
		Snapshot.BundleOwnership = EMountInspectorBundleOwnership::WaitingForRules;
		return;
	}

	TMap<FName, int32> BundleIndexByName;
	BundleIndexByName.Reserve(Snapshot.Bundles.Num());
	for (int32 BundleIndex = 0; BundleIndex < Snapshot.Bundles.Num(); ++BundleIndex)
	{
		BundleIndexByName.Add(Snapshot.Bundles[BundleIndex].Name, BundleIndex);
	}

	TArray<FString> UnmatchedPaths;
	for (int32 ContainerIndex = 0; ContainerIndex < Snapshot.Containers.Num(); ++ContainerIndex)
	{
		FMountInspectorContainer& Container = Snapshot.Containers[ContainerIndex];
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			TOptional<FMountInspectorFileEntry>& File = Container.Files[FileTypeIndex];
			if (!File.IsSet())
			{
				continue;
			}

			const FFileOwnership* Ownership = OwnershipByPath.Find(File->Path);
			if (Ownership == nullptr)
			{
				UnmatchedPaths.Add(File->Path);
				continue;
			}

			File->OwningBundle = Ownership->OwningBundle;
			File->SubsetExcludedBundle = Ownership->SubsetExcludedBundle;
			if (const int32* BundleIndex = BundleIndexByName.Find(File->OwningBundle))
			{
				Snapshot.Bundles[*BundleIndex].Files.Add({ ContainerIndex, static_cast<EMountInspectorFileType>(FileTypeIndex) });
			}
		}

		for (FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
		{
			const FFileOwnership* Ownership = OwnershipByPath.Find(CompanionFile.Path);
			if (Ownership == nullptr)
			{
				UnmatchedPaths.Add(CompanionFile.Path);
				continue;
			}

			CompanionFile.OwningBundle = Ownership->OwningBundle;
			CompanionFile.SubsetExcludedBundle = Ownership->SubsetExcludedBundle;
		}
	}

	if (UnmatchedPaths.IsEmpty())
	{
		// Only now, because a file still waiting for its owner would look unbundled.
		for (FMountInspectorContainer& Container : Snapshot.Containers)
		{
			Container.BundleWarnings = UE::MountInspector::Private::GetBundleWarnings(Container);
		}
		Snapshot.BundleOwnership = EMountInspectorBundleOwnership::Known;
		return;
	}

	Snapshot.BundleOwnership = EMountInspectorBundleOwnership::Matching;

	// Paths that turn up while a task is running are picked up by the next snapshot after it finishes.
	if (!OwnershipTask.IsValid())
	{
		OwnershipTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[TaskRules = Rules, Paths = MoveTemp(UnmatchedPaths)]()
			{
				TArray<TPair<FString, FFileOwnership>> Ownerships;
				Ownerships.Reserve(Paths.Num());
				for (const FString& Path : Paths)
				{
					Ownerships.Emplace(Path, UE::MountInspector::Private::FindOwnership(*TaskRules, Path));
				}
				return Ownerships;
			},
			LowLevelTasks::ETaskPriority::BackgroundNormal);
	}
}

bool FMountInspectorBundleGatherer::IsOwnershipReady() const
{
	return OwnershipTask.IsValid() && OwnershipTask.IsCompleted();
}

void FMountInspectorBundleGatherer::WaitForOwnership()
{
	if (OwnershipTask.IsValid())
	{
		OwnershipTask.Wait();
	}
}

void FMountInspectorBundleGatherer::CollectOwnership()
{
	if (!IsOwnershipReady())
	{
		return;
	}

	for (TPair<FString, FFileOwnership>& Ownership : OwnershipTask.GetResult())
	{
		OwnershipByPath.Add(MoveTemp(Ownership.Key), Ownership.Value);
	}
	OwnershipTask = UE::Tasks::TTask<TArray<TPair<FString, FFileOwnership>>>();
}

void FMountInspectorBundleGatherer::LoadRules()
{
	TSharedRef<TArray<FBundleRule>> NewRules = MakeShared<TArray<FBundleRule>>();
	Rules = NewRules;

	const FConfigFile* InstallBundleConfig = GConfig->FindConfigFile(GInstallBundleIni);
	if (InstallBundleConfig == nullptr)
	{
		return;
	}

	TSharedPtr<IInstallBundleManager> BundleManager = IInstallBundleManager::GetPlatformInstallBundleManager();
	TArray<TPair<FString, TArray<FRegexPattern>>> SubsetRegexList = InstallBundleUtil::LoadBundleSubsetRegexFromConfig(*InstallBundleConfig);

	for (TPair<FString, TArray<FRegexPattern>>& BundleRegex : InstallBundleUtil::LoadBundleRegexFromConfig(*InstallBundleConfig))
	{
		FBundleRule& Rule = NewRules->AddDefaulted_GetRef();
		Rule.BundleName = FName(BundleRegex.Key);
		Rule.FilePatterns = MoveTemp(BundleRegex.Value);

		TArray<FString> Subsets;
		InstallBundleConfig->GetArray(*(InstallBundleUtil::GetInstallBundleSectionPrefix() + BundleRegex.Key), TEXT("Subsets"), Subsets);

		const int32 SubsetIndex = InstallBundleUtil::SelectBundleSubset(BundleManager, BundleRegex.Key, Subsets);
		if (Subsets.IsValidIndex(SubsetIndex))
		{
			TArray<FRegexPattern>& SubsetPatterns = Rule.SubsetPatterns.Emplace();
			for (const TPair<FString, TArray<FRegexPattern>>& SubsetRegex : SubsetRegexList)
			{
				if (SubsetRegex.Key == Subsets[SubsetIndex])
				{
					SubsetPatterns.Append(SubsetRegex.Value);
				}
			}
		}
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
