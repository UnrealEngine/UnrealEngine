// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/BaseGameAssetRegistry.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Async/UniqueLock.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookPackageData.h"
#include "Cooker/CookProfilingPrivate.h"
#include "Cooker/CookSavePackageContext.h"
#include "CookOnTheSide/CookLog.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "Engine/AssetManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeRWLock.h"
#include "PlatformInfo.h"
#include "UObject/ObjectMacros.h"

static FEventRef GPreloadAREvent(EEventMode::ManualReset);
static FEventRef GPreloadARInfoEvent(EEventMode::ManualReset);
static FAssetRegistryState GPreloadedARState;
static FString GPreloadedARPath;

namespace UE::Cook
{

const FString& GetAssetRegistryFilename()
{
	static const FString AssetRegistryFilename = FString(TEXT("AssetRegistry.bin"));
	return AssetRegistryFilename;
}

}

bool UCookOnTheFlyServer::TryGetAllPackageFilenamesFromAssetRegistryFile(const FString& AssetRegistryPath,
	bool bVerifyPackagesExist, bool bSkipUncookedPackages,
	TArray<UE::Cook::FConstructPackageData>& OutPackageDatas) const
{
	using namespace UE::Cook;

	UE_SCOPED_COOKTIMER(GetAllPackageFilenamesFromAssetRegistry);
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*AssetRegistryPath));
	if (!Reader)
	{
		return false;
	}

	// is there a matching preloaded AR?
	GPreloadARInfoEvent->Wait();

	bool bHadPreloadedAR = false;
	FAssetRegistryState* LocalState = nullptr;
	TOptional<FAssetRegistryState> NonPreloadedState;
	if (AssetRegistryPath == GPreloadedARPath)
	{
		// make sure the Serialize call is done
		double Start = FPlatformTime::Seconds();
		GPreloadAREvent->Wait();
		double TimeWaiting = FPlatformTime::Seconds() - Start;
		UE_LOGF(LogCook, Display, "Blocked %.4f ms waiting for AR to finish loading", TimeWaiting * 1000.0);

		// if something went wrong, the num assets may be zero, in which case we do the normal load 
		bHadPreloadedAR = GPreloadedARState.GetNumAssets() > 0;
		LocalState = &GPreloadedARState;
	}
	else
	{
		NonPreloadedState.Emplace();
		LocalState = &NonPreloadedState.GetValue();
	}

	// if we didn't preload an AR, then we need to do a blocking load now
	if (!bHadPreloadedAR)
	{
		LocalState->Serialize(*Reader.Get(), FAssetRegistrySerializationOptions());
	}

	OutPackageDatas.Reset();
	const int32 NumAssets = LocalState->GetNumAssets();

	auto TryAddPackageFromAssetData = [this, &AssetRegistryPath, bVerifyPackagesExist, bSkipUncookedPackages]
	(const FAssetData& RegistryData, FConstructPackageData& OutData)
		{
			// bSkipUncookedPackages: callers may want to reevaluate (try cooking again) uncooked packages
			// (packages found empty when we cooked them before) and we should therefore not return them, or caller
			// may want to skip them for some other reason. Uncooked packages are identified by PackageFlags == 0.
			if (bSkipUncookedPackages && (RegistryData.PackageFlags == 0))
			{
				return false;
			}

			FName PackageName = RegistryData.PackageName;
			if (FPackageName::GetPackageMountPoint(PackageName.ToString()).IsNone())
			{
				// Skip any packages that are not currently mounted; if we tried to find their FileNames below
				// we would get log spam
				return false;
			}

			// For any PackageNames that already have PackageDatas, use their already-recorded FileName to finish
			// populating the ConstructData.
			FPackageData* ExistingPackageData = PackageDatas->FindPackageDataByPackageName(PackageName);
			if (ExistingPackageData)
			{
				OutData.PackageName = ExistingPackageData->GetPackageName(); // Might differ in capitalization
				OutData.NormalizedFileName = ExistingPackageData->GetFileName();
				return true;
			}

			FName CorrectCasePackageName;
			FName PackageFileName = FPackageDatas::LookupFileNameOnDisk(PackageName, true /* bRequireExists */,
				false /* bCreateAsMap */, &CorrectCasePackageName);
			if (!PackageFileName.IsNone())
			{
				OutData.PackageName = CorrectCasePackageName;
				OutData.NormalizedFileName = PackageFileName;
				return true;
			}

			bool bGeneratedPackage = !!(RegistryData.PackageFlags & PKG_CookGenerated);
			if (bVerifyPackagesExist && !bGeneratedPackage)
			{
				UE_LOGF(LogCook, Warning, "Could not resolve package %ls from %ls", *PackageName.ToString(), *AssetRegistryPath);
				return false;
			}
			// Do not report generated packages (eg WorldPartition cells) when creating a patch release.
			// Doing so results in including those packages in the cook, which is a problem for patches.
			// But reporting generated packages is required when cooking a DLC; we need to know not to cook them.
			else if (!bGeneratedPackage || IsCookingDLC())
			{
				const bool bContainsMap = !!(RegistryData.PackageFlags & PKG_ContainsMap);
				PackageFileName = FPackageDatas::LookupFileNameOnDisk(PackageName, false /* bRequireExists */,
					bContainsMap, &CorrectCasePackageName);
				if (!PackageFileName.IsNone())
				{
					OutData.PackageName = CorrectCasePackageName;
					OutData.NormalizedFileName = PackageFileName;
					return true;
				}
				else
				{
					return false;
				}
			}
			else
			{
				return false;
			}
		};

	{
		// Enumerate in parallel all assets from the LocalState and consider whether to keep each one.

		// Apply lock striping to reduce contention.
		constexpr int32 UNIQUEPACKAGENAMES_BUCKETS = 31; /* prime number for best distribution using modulo */

		struct FUniquePackageNames
		{
			FRWLock Lock;
			TSet<FName> Names;
		} UniquePackageNames[UNIQUEPACKAGENAMES_BUCKETS];

		TArray<const FAssetData*> StateAssets;
		StateAssets.Reserve(NumAssets);
		LocalState->EnumerateAllAssets([&StateAssets](const FAssetData& AssetData)
			{
				StateAssets.Add(&AssetData);
			});

		// We set the output packages size to the number of assets, even though the number of packages will be less than
		// the number of assets. We check for duplicates in a critical section inside the parallel for and skip the duplicate
		// work. We remove the entries for the skipped duplicates after the parallel for.
		// We are iterating over assets instead of packages because it is faster in the parallelfor to do the flat iteration over assets.
		OutPackageDatas.SetNum(NumAssets);
		// populate PackageNames in the output array
		ParallelFor(NumAssets,
			[&](int32 Index)
			{
				const FAssetData& RegistryData = *StateAssets[Index];

				const FName PackageName = RegistryData.PackageName;
				const uint32 NameHash = GetTypeHash(PackageName);
				FUniquePackageNames& Bucket = UniquePackageNames[NameHash % UNIQUEPACKAGENAMES_BUCKETS];
				bool bPackageAlreadyTested;
				{
					FWriteScopeLock ScopeLock(Bucket.Lock);
					Bucket.Names.FindOrAddByHash(NameHash, RegistryData.PackageName, &bPackageAlreadyTested);
				}
				if (bPackageAlreadyTested)
				{
					// There may be multiple assets per package, so an earlier (or concurrent) loop body may have already
					// tested the package. Skip acting on any further assets once we've already tested the package.  We
					// only consider the package data and do not make any per-asset decisions.
					return;
				}

				OutPackageDatas[Index].PackageName = PackageName;
				TryAddPackageFromAssetData(RegistryData, OutPackageDatas[Index]);
			}
		);

		OutPackageDatas.RemoveAllSwap([](FConstructPackageData& PackageData)
			{
				return PackageData.NormalizedFileName.IsNone();
			}, EAllowShrinking::No);
	}
	return true;
}

namespace UE::Cook
{

FString FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(const FString& ReleaseVersion,
	const FString& PlatformName)
{
	static FOneTimeCommandlineReader<FString> BasedOnReleaseVersionRoot(TEXT("-basedonreleaseversionroot="));
	return GetReleaseVersionAssetRegistryPath(ReleaseVersion, PlatformName, BasedOnReleaseVersionRoot.Value);
}

FString FBaseGameAssetRegistry::GetCreateReleaseVersionAssetRegistryPath(const FString& ReleaseVersion,
	const FString& PlatformName)
{
	static FOneTimeCommandlineReader<FString> CreateReleaseVersionRoot(TEXT("-createreleaseversionroot="));
	return GetReleaseVersionAssetRegistryPath(ReleaseVersion, PlatformName, CreateReleaseVersionRoot.Value);
}

FString FBaseGameAssetRegistry::GetReleaseVersionAssetRegistryPath(const FString& ReleaseVersion,
	const FString& PlatformName, const FString& RootOverride)
{
	// cache the ReleasesRoot because getting the ProjectDir is slow and has many string manipulations
	const FString* ReleasesRoot;
	if (RootOverride.IsEmpty())
	{
		const static FString DefaultReleasesRoot = FPaths::ProjectDir() / FString(TEXT("Releases"));
		ReleasesRoot = &DefaultReleasesRoot;
	}
	else
	{
		ReleasesRoot = &RootOverride;
	}
	return (*ReleasesRoot) / ReleaseVersion / PlatformName;
}

} // namespace UE::Cook

bool UCookOnTheFlyServer::TryGetAllPackageFilenamesFromBaseGameAssetRegistry(const FString& InPlatformName,
	const FString& BasedOnReleaseVersion, bool bVerifyPackagesExist, bool bSkipUncookedPackages,
	TArray<UE::Cook::FConstructPackageData>& OutPackageDatas, TArray<FString>& OutAttemptedNames,
	FString& OutOriginalSandboxRegistryFilename) const
{
	using namespace UE::Cook;

	OutAttemptedNames.Reset();

	FString& FileName = OutOriginalSandboxRegistryFilename;
	FileName =
		FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(BasedOnReleaseVersion, InPlatformName)
		/ TEXT("Metadata")
		/ GetDevelopmentAssetRegistryFilename();
	OutAttemptedNames.Add(FileName);
	bool bSucceeded = TryGetAllPackageFilenamesFromAssetRegistryFile(FileName,
		bVerifyPackagesExist, bSkipUncookedPackages, OutPackageDatas);
	if (bSucceeded)
	{
		return true;
	}

	FileName =
		FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(BasedOnReleaseVersion, InPlatformName)
		/ GetAssetRegistryFilename();
	OutAttemptedNames.Add(FileName);
	bSucceeded = TryGetAllPackageFilenamesFromAssetRegistryFile(FileName,
		bVerifyPackagesExist, bSkipUncookedPackages, OutPackageDatas);
	if (bSucceeded)
	{
		return true;
	}

	const PlatformInfo::FTargetPlatformInfo* PlatformInfo = PlatformInfo::FindPlatformInfo(*InPlatformName);
	if (PlatformInfo)
	{
		for (const PlatformInfo::FTargetPlatformInfo* PlatformFlavor : PlatformInfo->Flavors)
		{
			FileName =
				FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(BasedOnReleaseVersion, PlatformFlavor->Name.ToString())
				/ GetAssetRegistryFilename();
			OutAttemptedNames.Add(FileName);
			bSucceeded = TryGetAllPackageFilenamesFromAssetRegistryFile(FileName,
				bVerifyPackagesExist, bSkipUncookedPackages, OutPackageDatas);
			if (bSucceeded)
			{
				return true;
			}
		}
	}

	return false;
}

void UCookOnTheFlyServer::RecordDLCPackagesFromBaseGame(FBeginCookContext& BeginContext)
{
	UE_SCOPED_COOKTIMER(RecordDLCPackagesFromBaseGame);
	using namespace UE::Cook;

	if (!IsCookingDLC())
	{
		return;
	}

	// If we're only cooking the DLC plugin we don't need Development Asset Registry.
	// All references outside the plugin are never explored or cooked due to FRequestCluster::IsRequestCookable.
	if (IsCookingDLCPluginOnly())
	{
		FString DLCPath = GetMountedAssetPathForDLC();
		UE_LOGF(LogCook, Log, "Performing plugin only cook for: %ls", *DLCPath);
		return;
	}

	const ECookByTheBookOptions& CookOptions = CookByTheBookOptions->StartupOptions;
	const FString& BasedOnReleaseVersion = CookByTheBookOptions->BasedOnReleaseVersion;

	// If we're cooking against a fixed base, we don't need to verify the packages exist on disk, we simply want to use the Release Data 
	const bool bVerifyPackagesExist = !IsCookingAgainstFixedBase();
	const bool bReevaluateUncookedPackages = !!(CookOptions & ECookByTheBookOptions::DlcReevaluateUncookedAssets);

	// if we are cooking dlc we must be based on a release version cook
	check(!BasedOnReleaseVersion.IsEmpty());

	auto ReadDevelopmentAssetRegistry = [this, &BasedOnReleaseVersion, bVerifyPackagesExist, bReevaluateUncookedPackages]
	(TArray<FConstructPackageData>& OutPackageList, const FString& InPlatformName)
		{
			TArray<FString> AttemptedNames;
			FString OriginalSandboxRegistryFilename;
			bool bSucceeded = TryGetAllPackageFilenamesFromBaseGameAssetRegistry(InPlatformName,
				BasedOnReleaseVersion, bVerifyPackagesExist, bReevaluateUncookedPackages, OutPackageList,
				AttemptedNames, OriginalSandboxRegistryFilename);
			if (bSucceeded)
			{
				UE_LOGF(LogCook, Log, "Loaded assetregistry: %ls", *OriginalSandboxRegistryFilename);
			}
			else
			{
				UE_LOGF(LogCook, Warning, "Failed to load DevelopmentAssetRegistry for platform %ls. Attempted the following names:\n%ls",
					*InPlatformName, *FString::Join(AttemptedNames, TEXT("\n")));
			}
			return bSucceeded;
		};

	TArray<FConstructPackageData> OverridePackageList;
	FString DevelopmentAssetRegistryPlatformOverride;
	const bool bUsingDevRegistryOverride = FParse::Value(FCommandLine::Get(), TEXT("DevelopmentAssetRegistryPlatformOverride="), DevelopmentAssetRegistryPlatformOverride);
	if (bUsingDevRegistryOverride)
	{
		// Read the contents of the asset registry for the overriden platform. We'll use this for all requested platforms so we can just keep one copy of it here
		bool bReadSucceeded = ReadDevelopmentAssetRegistry(OverridePackageList, *DevelopmentAssetRegistryPlatformOverride);
		if (!bReadSucceeded || OverridePackageList.Num() == 0)
		{
			FString ExampleFile = FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(
				CookByTheBookOptions->BasedOnReleaseVersion, DevelopmentAssetRegistryPlatformOverride)
				/ TEXT("Metadata") / GetAssetRegistryFilename();
			UE_LOGF(LogCook, Fatal,
				"%ls based-on AssetRegistry file %ls for DevelopmentAssetRegistryPlatformOverride %ls. "
				"When cooking DLC, if DevelopmentAssetRegistryPlatformOverride is specified %ls is expected to exist under Release/<override> and contain some valid data. Terminating the cook.",
				!bReadSucceeded ? TEXT("Could not find") : TEXT("Empty"),
				*ExampleFile, *DevelopmentAssetRegistryPlatformOverride, *GetAssetRegistryFilename());
		}
	}

	bool bFirstAddExistingPackageDatas = true;
	for (const ITargetPlatform* TargetPlatform : BeginContext.TargetPlatforms)
	{
		TArray<FConstructPackageData> PackageList;
		FString PlatformNameString = TargetPlatform->PlatformName();
		FName PlatformName(*PlatformNameString);

		if (!bUsingDevRegistryOverride)
		{
			bool bReadSucceeded = ReadDevelopmentAssetRegistry(PackageList, PlatformNameString);
			// AllowUncookedAssetReferences governs references to uncooked assets; it does not permit cooking without
			// the base manifest, which would silently recook the entire base game into the DLC.
			const bool bAllowMissingBaseGameAssetRegistry =
				FParse::Param(FCommandLine::Get(), TEXT("AllowMissingBaseGameAssetRegistry"));
			if (!bReadSucceeded && !bAllowMissingBaseGameAssetRegistry)
			{
				FString ExampleFile = FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(
					CookByTheBookOptions->BasedOnReleaseVersion, PlatformNameString)
					/ TEXT("Metadata") / GetDevelopmentAssetRegistryFilename();
				UE_LOGF(LogCook, Fatal,
					"Could not find based-on AssetRegistry file %ls for platform %ls (all attempted paths are in the warning above). "
					"When cooking DLC, %ls is expected to exist under Release/<platform>/Metadata for each platform being cooked. (Use DevelopmentAssetRegistryPlatformOverride=<PlatformName> to specify an override platform that all platforms should use, or pass -AllowMissingBaseGameAssetRegistry to cook everything reachable instead). Terminating the cook.",
					*ExampleFile, *PlatformNameString, GetDevelopmentAssetRegistryFilename());
			}
		}

		int32 UnusedBaseGameNumForOtherPlatforms = 0;
		int32& NumForStatusReporting = bFirstAddExistingPackageDatas ? this->PackageDataFromBaseGameNum : UnusedBaseGameNumForOtherPlatforms;
		TArray<FConstructPackageData>& ActivePackageList = OverridePackageList.Num() > 0 ? OverridePackageList : PackageList;
		if (ActivePackageList.Num() > 0)
		{
			PackageDatas->AddExistingPackageDatasForPlatform(ActivePackageList, TargetPlatform,
				bFirstAddExistingPackageDatas, NumForStatusReporting);
		}

		{
			// allow game or plugins to modify if certain packages from the base game should be recooked.
			TArray<FName> PlatformBasedPackages;
			PlatformBasedPackages.Reset(ActivePackageList.Num());
			for (UE::Cook::FConstructPackageData& PackageData : ActivePackageList)
			{
				PlatformBasedPackages.Add(PackageData.NormalizedFileName);
			}

			TSet<FName> PackagesToClearCookResults;
			UAssetManager::Get().ModifyDLCBasePackages(TargetPlatform, PlatformBasedPackages, PackagesToClearCookResults);
			if (PackagesToClearCookResults.Num())
			{
				PackageDatas->ClearCookResultsForPackages(PackagesToClearCookResults, TargetPlatform, NumForStatusReporting);
			}
		}
		bFirstAddExistingPackageDatas = false;
	}

	FString ExtraReleaseVersionAssetsFile;
	const bool bUsingExtraReleaseVersionAssets = FParse::Value(FCommandLine::Get(), TEXT("ExtraReleaseVersionAssets="), ExtraReleaseVersionAssetsFile);
	if (bUsingExtraReleaseVersionAssets)
	{
		// read AssetPaths out of the file and add them as already-cooked PackageDatas
		TArray<FString> OutAssetPaths;
		FPaths::MakePlatformFilename(ExtraReleaseVersionAssetsFile);
		FString FullPathFromBaseDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir(), ExtraReleaseVersionAssetsFile);
		FString FullPathFromRootDir = FPaths::ConvertRelativePathToFull(FPaths::RootDir(), ExtraReleaseVersionAssetsFile);
		if (!FFileHelper::LoadFileToStringArray(OutAssetPaths, *FullPathFromBaseDir))
		{
			ensureMsgf(FFileHelper::LoadFileToStringArray(OutAssetPaths, *FullPathFromRootDir), TEXT("Failed to load from %s or %s"), *FullPathFromBaseDir, *FullPathFromRootDir);
		}

		for (const FString& AssetPath : OutAssetPaths)
		{
			if (FPackageData* PackageData = PackageDatas->TryAddPackageDataByFileName(FName(*AssetPath)))
			{
				for (const ITargetPlatform* TargetPlatform : BeginContext.TargetPlatforms)
				{
					{
						FPackagePlatformData& PlatformData = PackageData->FindOrAddPlatformData(TargetPlatform);
						if (!PlatformData.IsCookAttempted() && TargetPlatform == BeginContext.TargetPlatforms[0])
						{
							++PackageDataFromBaseGameNum;
						}
						PlatformData.SetWhereCooked(EWhereCooked::ExtraReleaseVersionAssets);
					}
					PackageData->SetPlatformCooked(TargetPlatform, ECookResult::Succeeded, /*bWasCookedThisSession=*/false);
				}
			}
			else
			{
				UE_LOGF(LogCook, Error, "Failed to resolve package data for ExtraReleaseVersionAsset [%ls]", *AssetPath);
			}
		}
	}
}

// allow for a command line to start async preloading a Development AssetRegistry if requested
static FDelayedAutoRegisterHelper GPreloadARHelper(EDelayedRegisterRunPhase::EarliestPossiblePluginsLoaded, []()
	{
		using namespace UE::Cook;

		// if we don't want to preload, then do nothing here
		if (!FParse::Param(FCommandLine::Get(), TEXT("PreloadDevAR")))
		{
			GPreloadAREvent->Trigger();
			GPreloadARInfoEvent->Trigger();
			return;
		}

		// kick off a thread to preload the DevelopmentAssetRegistry
		Async(EAsyncExecution::Thread, []()
			{
				FString BasedOnReleaseVersion;
				FString DevelopmentAssetRegistryPlatformOverride;
				// some manual commandline processing - we don't have the cooker params set properly yet - but this is not a generic solution, it is opt-in
				if (FParse::Value(FCommandLine::Get(), TEXT("BasedOnReleaseVersion="), BasedOnReleaseVersion) &&
					FParse::Value(FCommandLine::Get(), TEXT("DevelopmentAssetRegistryPlatformOverride="), DevelopmentAssetRegistryPlatformOverride))
				{
					// get the AR file path and see if it exists
					GPreloadedARPath = FBaseGameAssetRegistry::GetBasedOnReleaseVersionAssetRegistryPath(
						BasedOnReleaseVersion, DevelopmentAssetRegistryPlatformOverride)
						/ TEXT("Metadata")
						/ GetDevelopmentAssetRegistryFilename();

					// now that the info has been set, we can allow the other side of this code to check the ARPath
					GPreloadARInfoEvent->Trigger();

					TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*GPreloadedARPath));
					if (Reader)
					{
						GPreloadedARState.Serialize(*Reader.Get(), FAssetRegistrySerializationOptions());
					}
				}
				else
				{
					GPreloadARInfoEvent->Trigger();
				}

				GPreloadAREvent->Trigger();
			}
		);
	}
);
