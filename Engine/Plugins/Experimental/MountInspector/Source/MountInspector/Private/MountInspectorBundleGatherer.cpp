// Copyright Epic Games, Inc. All Rights Reserved.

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
FName FindOwningBundle(TConstArrayView<FMountInspectorBundleGatherer::FBundleRule> Rules, const FString& FullPath)
{
	for (const FMountInspectorBundleGatherer::FBundleRule& Rule : Rules)
	{
		if (!MatchesAnyPattern(Rule.FilePatterns, FullPath))
		{
			continue;
		}

		if (!Rule.SubsetPatterns.IsSet() || MatchesAnyPattern(*Rule.SubsetPatterns, FullPath))
		{
			return Rule.BundleName;
		}
		break;
	}

	return FName();
}

} // namespace UE::MountInspector::Private

FMountInspectorBundleGatherer::~FMountInspectorBundleGatherer()
{
	WaitForOwnership();
}

void FMountInspectorBundleGatherer::Gather()
{
	Bundles.Reset();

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
		for (const TPair<EInstallBundleInstallState, EMountInspectorBundleState>& StateMapping : StateMappings)
		{
			TArray<FName> BundleNames;
			if (BundleManager->GetAllBundlesWithState(StateMapping.Key, BundleNames) == EInstallBundleResult::OK)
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
	}

	Bundles.Sort([](const FMountInspectorBundle& A, const FMountInspectorBundle& B)
		{
			return A.Name.LexicalLess(B.Name);
		});
}

void FMountInspectorBundleGatherer::ApplyToSnapshot(FMountInspectorSnapshot& Snapshot)
{
	Snapshot.bBundleManagerAvailable = bBundleManagerAvailable;
	Snapshot.Bundles = Bundles;
	Snapshot.bBundleOwnershipPending = false;

	// Collected before the early return, or a task that finishes after the manager went away stays ready forever and
	// UpdateBackgroundWork would rebuild on every call.
	CollectOwnership();

	// Rules stay loaded if the manager later goes away, but without a manager the snapshot has no bundle information.
	if (!bBundleManagerAvailable || !Rules.IsValid())
	{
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
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			TOptional<FMountInspectorFileEntry>& File = Snapshot.Containers[ContainerIndex].Files[FileTypeIndex];
			if (!File.IsSet())
			{
				continue;
			}

			const FName* OwningBundle = OwningBundleByPath.Find(File->Path);
			if (OwningBundle == nullptr)
			{
				UnmatchedPaths.Add(File->Path);
				continue;
			}

			File->OwningBundle = *OwningBundle;
			if (const int32* BundleIndex = BundleIndexByName.Find(File->OwningBundle))
			{
				Snapshot.Bundles[*BundleIndex].Files.Add({ ContainerIndex, static_cast<EMountInspectorFileType>(FileTypeIndex) });
			}
		}
	}

	if (UnmatchedPaths.IsEmpty())
	{
		return;
	}

	Snapshot.bBundleOwnershipPending = true;

	// Paths that turn up while a task is running are picked up by the next snapshot after it finishes.
	if (!OwnershipTask.IsValid())
	{
		OwnershipTask = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[TaskRules = Rules, Paths = MoveTemp(UnmatchedPaths)]()
			{
				TArray<TPair<FString, FName>> OwningBundles;
				OwningBundles.Reserve(Paths.Num());
				for (const FString& Path : Paths)
				{
					OwningBundles.Emplace(Path, UE::MountInspector::Private::FindOwningBundle(*TaskRules, Path));
				}
				return OwningBundles;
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

	for (TPair<FString, FName>& OwningBundle : OwnershipTask.GetResult())
	{
		OwningBundleByPath.Add(MoveTemp(OwningBundle.Key), OwningBundle.Value);
	}
	OwnershipTask = UE::Tasks::TTask<TArray<TPair<FString, FName>>>();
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
