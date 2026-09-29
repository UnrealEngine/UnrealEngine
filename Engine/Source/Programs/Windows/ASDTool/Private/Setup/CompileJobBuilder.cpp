// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileJobBuilder.h"
#include "Commands/ASDToolCommands.h"

#include "Setup/ASDCompileJobList.h"
#include "CompileDiscovery.h"
#include "CompileProfile.h"

#include "ASDCompression.h"
#include "ASDPSDBManifest.h"
#include "ASDUtils.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace ASDTool
{

using ASDCore::FASDCompileJobList;
using ASDCore::FASDCompileJobItem;
using ASDCore::FApplicationDesc;

// ================================================================================================
// Job-list construction (ported from ASDTool SetupCompileJobs) -- discover plugins/adapters,
// apply the compile profile, form the (plugin x family x ABI x SODB) job set in memory.
// ================================================================================================

/** Resolve SODBPath (single file or directory) into a flat list of absolute .sodb file paths. */
static bool CollectSODBFiles(const FString& SODBPath, TArray<FString>& OutSODBFiles)
{
	if (FPaths::FileExists(SODBPath))
	{
		OutSODBFiles.Add(FPaths::ConvertRelativePathToFull(SODBPath));
	}
	else if (FPaths::DirectoryExists(SODBPath))
	{
		IFileManager::Get().FindFiles(OutSODBFiles, *SODBPath, TEXT(".sodb"));
		for (FString& File : OutSODBFiles)
		{
			File = FPaths::ConvertRelativePathToFull(SODBPath / File);
		}
	}
	else
	{
		UE_LOGF(LogASDTool, Error, "SODBPath '%ls' is not a valid file or directory", *SODBPath);
		return false;
	}

	if (OutSODBFiles.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "No .sodb files found at '%ls'", *SODBPath);
		return false;
	}
	UE_LOGF(LogASDTool, Display, "Found %d SODB file(s)", OutSODBFiles.Num());
	return true;
}

/** Emit one or more FASDCompileJobItem entries for a single (Plugin, Family) pair, applying the
 *  AdapterFamily/ABI/LocalAdapter filters. */
static void BuildCompileJobsForFamily(
	const FBuildCompileJobListParams& Params,
	const FCompilerPlugin& Plugin,
	const FAdapterFamily& Family,
	const TArray<FLocalAdapterInfo>& LocalAdapters,
	const TArray<FString>& SODBFiles,
	TArray<FASDCompileJobItem>& OutJobs)
{
	// AdapterFamily / ABI: skip mismatched families; with ABI, require an exact match.
	if (!Params.AdapterFamily.IsEmpty())
	{
		if (Family.Name != Params.AdapterFamily)
		{
			return;
		}
		if (Params.ABI != 0 && !Family.ABIVersions.Contains(Params.ABI))
		{
			return;
		}
	}
	else if (Params.bLocalAdapter)
	{
		// Keep only families that match an installed GPU and overlap its supported ABI range.
		bool bMatchesLocal = false;
		for (const FLocalAdapterInfo& LocalAdapter : LocalAdapters)
		{
			if (Family.Name != LocalAdapter.FamilyName)
			{
				continue;
			}
			for (uint64 PluginABI : Family.ABIVersions)
			{
				if (PluginABI >= LocalAdapter.MinABIVersion && PluginABI <= LocalAdapter.MaxABIVersion)
				{
					bMatchesLocal = true;
					break;
				}
			}
			if (bMatchesLocal)
			{
				break;
			}
		}
		if (!bMatchesLocal)
		{
			return;
		}
	}

	TArray<uint64> ABIsToCompile;
	if (!Params.AdapterFamily.IsEmpty() && Params.ABI != 0)
	{
		ABIsToCompile.Add(Params.ABI);
	}
	else
	{
		ABIsToCompile = Family.ABIVersions;
	}

	const FString SafeFamilyName = ASDCore::SanitizeAdapterFamilyName(Family.Name);

	for (uint64 ABI : ABIsToCompile)
	{
		for (const FString& SODBFile : SODBFiles)
		{
			const FString SODBName = FPaths::GetBaseFilename(SODBFile);
			FASDCompileJobItem Job;
			Job.AdapterFamily   = Family.Name;
			Job.ABI             = ABI;
			Job.SODBPath        = SODBFile;
			Job.SODBName        = SODBName;
			Job.OutputPath      = Params.OutputDir / SafeFamilyName / FString::Printf(TEXT("abi_%llu"), ABI) / (SODBName + TEXT(".psdb"));
			Job.PluginDLL       = Plugin.DllPath;
			Job.IHV             = Plugin.IHVName;
			Job.CompilerVersion = Plugin.CompilerVersion;
			OutJobs.Add(MoveTemp(Job));
		}
	}
}

static bool TryParseLatestDriverCount(const FString& Token, int32& OutCount)
{
	OutCount = 0;
	if (Token.Equals(TEXT("Latest"), ESearchCase::IgnoreCase))
	{
		OutCount = 1;
		return true;
	}
	if (!Token.StartsWith(TEXT("Latest"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (!Token.StartsWith(TEXT("Latest:"), ESearchCase::IgnoreCase) || Token.Len() == 7)
	{
		return false;
	}

	int32 Count = 0;
	for (int32 Index = 7; Index < Token.Len(); ++Index)
	{
		const TCHAR Character = Token[Index];
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
		const int32 Digit = Character - TEXT('0');
		if (Count > (MAX_int32 - Digit) / 10)
		{
			return false;
		}
		Count = Count * 10 + Digit;
	}
	OutCount = Count;
	return Count > 0;
}

/** Compare dot-separated numeric versions component-wise. Returns -1, 0, or 1. */
static int32 CompareVersionStrings(const FString& A, const FString& B)
{
	TArray<FString> PartsA;
	TArray<FString> PartsB;
	A.ParseIntoArray(PartsA, TEXT("."));
	B.ParseIntoArray(PartsB, TEXT("."));
	const int32 Count = FMath::Max(PartsA.Num(), PartsB.Num());
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint64 NA = (Index < PartsA.Num()) ? FCString::Strtoui64(*PartsA[Index], nullptr, 10) : 0;
		const uint64 NB = (Index < PartsB.Num()) ? FCString::Strtoui64(*PartsB[Index], nullptr, 10) : 0;
		if (NA < NB)
		{
			return -1;
		}
		if (NA > NB)
		{
			return 1;
		}
	}
	return 0;
}

/** Keep versions scoped to their IHV even if two vendors use the same version string. */
static TMap<FString, TArray<FString>> ResolveLatestDriverVersions(const TArray<FCompilerPlugin>& Plugins, int32 Count)
{
	TMap<FString, TArray<FString>> LatestPerIHV;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		LatestPerIHV.FindOrAdd(Plugin.IHVName).AddUnique(Plugin.CompilerVersion);
	}

	for (TPair<FString, TArray<FString>>& Pair : LatestPerIHV)
	{
		Pair.Value.Sort([](const FString& A, const FString& B)
		{
			const int32 Comparison = CompareVersionStrings(A, B);
			return Comparison != 0 ? Comparison > 0 : A.Compare(B) > 0;
		});
		Pair.Value.SetNum(FMath::Min(Count, Pair.Value.Num()));
		UE_LOGF(LogASDTool, Display, "Latest:%d for %ls: %ls", Count, *Pair.Key, *FString::Join(Pair.Value, TEXT(", ")));
	}
	return LatestPerIHV;
}

/** Log a warning for each adapter family in FilterNames that no discovered plugin provides. */
static void LogUnknownAdapterFamilies(
	const TArray<FCompilerPlugin>& Plugins,
	const TSet<FString>& FilterNames,
	const FString& ProfileName)
{
	TSet<FString> KnownFamilies;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			KnownFamilies.Add(Family.Name);
		}
	}
	for (const FString& Name : FilterNames)
	{
		if (!KnownFamilies.Contains(Name))
		{
			UE_LOGF(LogASDTool, Display,
				"Profile '%ls': adapter family '%ls' is not provided by any discovered plugin "
				"(possible typo, or the family exists for the IHV but isn't installed locally).",
				*ProfileName, *Name);
		}
	}
}

/** Log a warning for each driver version in FilterVersions that no discovered plugin provides. */
static void LogUnknownDriverVersions(
	const TArray<FCompilerPlugin>& Plugins,
	const TSet<FString>& FilterVersions,
	const FString& ProfileName)
{
	TSet<FString> KnownVersions;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		KnownVersions.Add(Plugin.CompilerVersion);
	}
	for (const FString& Name : FilterVersions)
	{
		if (!KnownVersions.Contains(Name))
		{
			UE_LOGF(LogASDTool, Display,
				"Profile '%ls': driver version '%ls' is not provided by any discovered plugin "
				"(possible typo, or the driver isn't installed locally).",
				*ProfileName, *Name);
		}
	}
}

/** Apply the compile-profile family/driver filters to a pre-built job array (in place). */
bool ApplyCompileProfile(
	const FASDCompileProfile& Profile,
	const TArray<FCompilerPlugin>& Plugins,
	TArray<FASDCompileJobItem>& Jobs,
	FString& OutError)
{
	checkf(Profile.bEnabled,       TEXT("ApplyCompileProfile called with a disabled profile"));
	checkf(!Profile.bLocalAdapter, TEXT("ApplyCompileProfile called with a LocalAdapter profile"));

	// --- Adapter family axis ---
	TSet<FString> FamilyFilter(Profile.AdapterFamilyList);
	if (Profile.AdapterFamilyMode != EASDAxisMode::NoFilter)
	{
		LogUnknownAdapterFamilies(Plugins, FamilyFilter, Profile.Name);
	}

	// --- Driver version axis ---
	TSet<FString> DriverFilter;
	int32 LatestCount = 0;
	for (const FString& Entry : Profile.DriverVersionList)
	{
		int32 EntryCount = 0;
		if (!TryParseLatestDriverCount(Entry, EntryCount))
		{
			OutError = FString::Printf(
				TEXT("Profile '%s': invalid driver selector '%s'. Use Latest or Latest:N with N from 1 to %d."),
				*Profile.Name, *Entry, MAX_int32);
			return false;
		}
		if (EntryCount > 0)
		{
			LatestCount = FMath::Max(LatestCount, EntryCount);
		}
		else
		{
			DriverFilter.Add(Entry);
		}
	}
	TMap<FString, TArray<FString>> LatestPerIHV;
	if (LatestCount > 0)
	{
		LatestPerIHV = ResolveLatestDriverVersions(Plugins, LatestCount);
	}
	if (Profile.DriverVersionMode != EASDAxisMode::NoFilter)
	{
		LogUnknownDriverVersions(Plugins, DriverFilter, Profile.Name);
	}

	// TODO: ABI-range-aware filtering.
	Jobs.RemoveAll([&Profile, &FamilyFilter, &DriverFilter, &LatestPerIHV](const FASDCompileJobItem& Job)
	{
		if (Profile.AdapterFamilyMode == EASDAxisMode::Supported)
		{
			if (!FamilyFilter.Contains(Job.AdapterFamily))
			{
				return true;
			}
		}
		else if (Profile.AdapterFamilyMode == EASDAxisMode::Excluded)
		{
			if (FamilyFilter.Contains(Job.AdapterFamily))
			{
				return true;
			}
		}

		const TArray<FString>* LatestVersions = LatestPerIHV.Find(Job.IHV);
		const bool bMatchesDriver = DriverFilter.Contains(Job.CompilerVersion)
			|| (LatestVersions != nullptr && LatestVersions->Contains(Job.CompilerVersion));
		if (Profile.DriverVersionMode == EASDAxisMode::Supported)
		{
			if (!bMatchesDriver)
			{
				return true;
			}
		}
		else if (Profile.DriverVersionMode == EASDAxisMode::Excluded)
		{
			if (bMatchesDriver)
			{
				return true;
			}
		}

		return false;
	});

	if (Jobs.IsEmpty())
	{
		OutError = FString::Printf(
			TEXT("Profile '%s': filter produced an empty job set. ")
			TEXT("Check Supported/Excluded lists against discovered plugins."),
			*Profile.Name);
		return false;
	}

	return true;
}

bool DeduplicateCompileJobs(TArray<FASDCompileJobItem>& Jobs, FString& OutError)
{
	TMap<FString, TArray<int32>> GroupIndices;
	for (int32 Index = 0; Index < Jobs.Num(); ++Index)
	{
		FString NormalizedOutputPath = FPaths::ConvertRelativePathToFull(Jobs[Index].OutputPath);
		FPaths::NormalizeFilename(NormalizedOutputPath);
		NormalizedOutputPath = NormalizedOutputPath.ToLower();
		GroupIndices.FindOrAdd(NormalizedOutputPath).Add(Index);
	}

	TSet<int32> WinningIndexSet;
	for (const TPair<FString, TArray<int32>>& Group : GroupIndices)
	{
		const TArray<int32>& Indices = Group.Value;
		const FASDCompileJobItem& FirstJob = Jobs[Indices[0]];
		FString NormalizedSODBPath = FPaths::ConvertRelativePathToFull(FirstJob.SODBPath);
		FPaths::NormalizeFilename(NormalizedSODBPath);
		NormalizedSODBPath = NormalizedSODBPath.ToLower();

		for (int32 Index : Indices)
		{
			const FASDCompileJobItem& Job = Jobs[Index];
			FString JobSODBPath = FPaths::ConvertRelativePathToFull(Job.SODBPath);
			FPaths::NormalizeFilename(JobSODBPath);
			JobSODBPath = JobSODBPath.ToLower();
			if (Job.IHV != FirstJob.IHV || Job.AdapterFamily != FirstJob.AdapterFamily
				|| Job.ABI != FirstJob.ABI || JobSODBPath != NormalizedSODBPath)
			{
				OutError = FString::Printf(
					TEXT("Incompatible jobs share PSDB output path '%s': '%s'/%s/%llu/%s conflicts with '%s'/%s/%llu/%s."),
					*FirstJob.OutputPath, *FirstJob.IHV, *FirstJob.AdapterFamily, FirstJob.ABI, *FirstJob.SODBPath,
					*Job.IHV, *Job.AdapterFamily, Job.ABI, *Job.SODBPath);
				return false;
			}
		}

		int32 WinningIndex = Indices[0];
		for (int32 Index : Indices)
		{
			const FASDCompileJobItem& Candidate = Jobs[Index];
			const FASDCompileJobItem& Winner = Jobs[WinningIndex];
			const int32 VersionComparison = CompareVersionStrings(Candidate.CompilerVersion, Winner.CompilerVersion);
			if (VersionComparison > 0)
			{
				WinningIndex = Index;
			}
		}

		const FString& WinningVersion = Jobs[WinningIndex].CompilerVersion;
		const FString& WinningPlugin = Jobs[WinningIndex].PluginDLL;
		for (int32 Index : Indices)
		{
			const FASDCompileJobItem& Candidate = Jobs[Index];
			if (CompareVersionStrings(Candidate.CompilerVersion, WinningVersion) == 0
				&& Candidate.PluginDLL != WinningPlugin)
			{
				OutError = FString::Printf(
					TEXT("Ambiguous duplicate PSDB output '%s': maximum compiler version '%s' comes from plugins '%s' and '%s'."),
					*FirstJob.OutputPath, *WinningVersion, *WinningPlugin, *Candidate.PluginDLL);
				return false;
			}
		}

		WinningIndexSet.Add(WinningIndex);
		for (int32 Index : Indices)
		{
			if (Index != WinningIndex)
			{
				UE_LOGF(LogASDTool, Display,
					"Dropping duplicate PSDB job for '%ls': compiler '%ls'/'%ls' replaced by '%ls'/'%ls'.",
					*Jobs[Index].OutputPath, *Jobs[Index].CompilerVersion, *Jobs[Index].PluginDLL,
					*WinningVersion, *WinningPlugin);
			}
		}
	}

	TArray<FASDCompileJobItem> DeduplicatedJobs;
	DeduplicatedJobs.Reserve(WinningIndexSet.Num());
	for (int32 Index = 0; Index < Jobs.Num(); ++Index)
	{
		if (WinningIndexSet.Contains(Index))
		{
			DeduplicatedJobs.Add(MoveTemp(Jobs[Index]));
		}
	}
	Jobs = MoveTemp(DeduplicatedJobs);
	return true;
}

static bool ResolveSetupAndDiscover(
	const FBuildCompileJobListParams& Params,
	FBuildCompileJobListParams& OutEffectiveSetup,
	TOptional<FASDCompileProfile>& OutProfile,
	TArray<FCompilerPlugin>& OutPlugins,
	TArray<FLocalAdapterInfo>& OutLocalAdapters,
	TArray<FString>& OutSODBFiles,
	FString& OutError)
{
	// Resolve the compile profile (if any). LoadCompileProfile dispatches Disabled / LocalAdapter
	// via its enum result.
	OutEffectiveSetup = Params;
	switch (LoadCompileProfile(Params.CompileProfileFile, Params.ProfileName, OutProfile))
	{
	case EASDLoadProfileResult::NoProfileFile:
	case EASDLoadProfileResult::Loaded:
		break;
	case EASDLoadProfileResult::LocalAdapter:
		OutEffectiveSetup.bLocalAdapter = true;
		break;
	case EASDLoadProfileResult::Disabled:
		OutError = TEXT("Compile profile is disabled (Enabled=false); nothing to compile.");
		return false;
	case EASDLoadProfileResult::Error:
		OutError = TEXT("Failed to load compile profile (see log).");
		return false;
	default:
		checkNoEntry();
	}

	// Discover IHV plugins + adapter families.
	int32 TotalFamilies = 0;
	if (DiscoverAndEnumeratePlugins(OutEffectiveSetup.PluginDir, OutPlugins, TotalFamilies) != 0)
	{
		OutError = TEXT("Plugin discovery failed (see log).");
		return false;
	}

	// LocalAdapters drives the family-restriction filter in BuildCompileJobsForFamily.
	if (OutEffectiveSetup.bLocalAdapter)
	{
		if (EnumerateAndLogLocalAdapters(OutLocalAdapters) != 0)
		{
			OutError = TEXT("Local adapter enumeration failed (see log).");
			return false;
		}
	}

	if (!CollectSODBFiles(OutEffectiveSetup.SODBPath, OutSODBFiles))
	{
		OutError = FString::Printf(TEXT("No SODB inputs at '%s'."), *OutEffectiveSetup.SODBPath);
		return false;
	}

	return true;
}

// Coverage uses raw (family, ABI), independent of IHV/compiler/plugin versions.
// The caller validates the SODB hash and reuses the baseline application identity.
static FString MakeCoverageKey(const FString& Family, uint64 ABI)
{
	return Family + TEXT("|") + LexToString(ABI);
}

int32 FilterJobsAgainstManifest(
	const ASDCore::FASDPSDBManifest& Manifest,
	TArray<FASDCompileJobItem>& Jobs)
{
	TSet<FString> CoveredPairs;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Manifest.Files)
	{
		CoveredPairs.Add(MakeCoverageKey(Entry.AdapterFamily, Entry.ABI));
	}

	const int32 JobsBeforeFilter = Jobs.Num();
	Jobs.RemoveAll([&CoveredPairs](const FASDCompileJobItem& Job)
	{
		return CoveredPairs.Contains(MakeCoverageKey(Job.AdapterFamily, Job.ABI));
	});

	return JobsBeforeFilter - Jobs.Num();
}

static bool ValidateAndFilterAgainstManifest(
	const FBuildCompileJobListParams& Params,
	const TArray<FString>& SODBFiles,
	TArray<FASDCompileJobItem>& Jobs,
	int32& OutSkipped,
	FApplicationDesc& OutAppDesc,
	FString& OutError)
{
	OutSkipped = 0;
	OutAppDesc = Params.AppDesc;
	if (Params.ExistingManifestPath.IsEmpty())
	{
		return true;
	}

	TArray<uint8> ManifestData;
	if (!FFileHelper::LoadFileToArray(ManifestData, *Params.ExistingManifestPath))
	{
		OutError = FString::Printf(TEXT("Could not read existing manifest '%s'."), *Params.ExistingManifestPath);
		return false;
	}

	ASDCore::FASDPSDBManifest Manifest;
	if (!ASDCore::ParseASDPSDBManifest(ManifestData, Manifest, OutError))
	{
		OutError = FString::Printf(TEXT("Existing manifest is invalid: %s"), *OutError);
		return false;
	}

	if (Manifest.Identity.AppName.TrimStartAndEnd().IsEmpty()
		|| Manifest.Identity.ExeFilename.TrimStartAndEnd().IsEmpty()
		|| Manifest.Identity.EngineName.TrimStartAndEnd().IsEmpty())
	{
		OutError = TEXT("Baseline manifest has incomplete application identity: appName, exeFilename and engineName must not be blank.");
		return false;
	}

	if (Manifest.SODBId.IsZero())
	{
		OutError = TEXT("An incremental baseline must identify its source SODB; an empty delta is not a baseline.");
		return false;
	}

	for (const FString& SODBFile : SODBFiles)
	{
		// Match the uncompressed SODB hash recorded by the compile pipeline.
		if (!ASDCore::DecompressFileInPlace(SODBFile, ASDCore::SODBCompressedMagic))
		{
			OutError = FString::Printf(TEXT("Could not decompress SODB '%s' for incremental validation."), *SODBFile);
			return false;
		}

		FIoHash SODBHash;
		int64 SODBSize = 0;
		if (!ASDCore::HashFileContents(SODBFile, SODBHash, SODBSize))
		{
			OutError = FString::Printf(TEXT("Could not hash SODB '%s' for incremental validation."), *SODBFile);
			return false;
		}
		if (SODBHash != Manifest.SODBId)
		{
			OutError = FString::Printf(
				TEXT("SODB '%s' hash '%s' does not match existing manifest SODB ID '%s'."),
				*SODBFile, *LexToString(SODBHash), *LexToString(Manifest.SODBId));
			return false;
		}
	}

	// ExePath is not serialized in the manifest; retain the caller's local path.
	OutAppDesc = Manifest.Identity;
	OutAppDesc.ExePath = Params.AppDesc.ExePath;
	OutSkipped = FilterJobsAgainstManifest(Manifest, Jobs);
	return true;
}

bool BuildCompileJobList(const FBuildCompileJobListParams& Params, FASDCompileJobList& OutJobList, FString& OutError)
{
	// Phase 1 -- resolve profile, discover plugins, collect SODB files.
	FBuildCompileJobListParams EffectiveSetup;
	TOptional<FASDCompileProfile> Profile;
	TArray<FCompilerPlugin> Plugins;
	TArray<FLocalAdapterInfo> LocalAdapters;
	TArray<FString> SODBFiles;
	if (!ResolveSetupAndDiscover(Params, EffectiveSetup, Profile, Plugins, LocalAdapters, SODBFiles, OutError))
	{
		return false;
	}

	int32 TotalCandidates = 0;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			TotalCandidates += Family.ABIVersions.Num() * SODBFiles.Num();
		}
	}

	TArray<FASDCompileJobItem> Jobs;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			BuildCompileJobsForFamily(EffectiveSetup, Plugin, Family, LocalAdapters, SODBFiles, Jobs);
		}
	}

	if (Profile.IsSet())
	{
		FString FilterError;
		if (!ApplyCompileProfile(*Profile, Plugins, Jobs, FilterError))
		{
			OutError = FilterError;
			return false;
		}
	}

	const int32 NumFilteredJobs = TotalCandidates - Jobs.Num();
	const int32 JobsBeforeDeduplication = Jobs.Num();
	if (!DeduplicateCompileJobs(Jobs, OutError))
	{
		return false;
	}
	const int32 NumDeduplicatedJobs = JobsBeforeDeduplication - Jobs.Num();
	if (Jobs.IsEmpty())
	{
		OutError = TEXT("No compile jobs produced. Check filters against discovered plugins.");
		return false;
	}

	int32 NumSkippedByBaseline = 0;
	if (!ValidateAndFilterAgainstManifest(EffectiveSetup, SODBFiles, Jobs, NumSkippedByBaseline, OutJobList.AppDesc, OutError))
	{
		return false;
	}

	UE_LOGF(LogASDTool, Display,
		"Compile jobs to run: %d  (filtered %d, deduplicated %d, skipped by baseline %d, of %d candidates)",
		Jobs.Num(), NumFilteredJobs, NumDeduplicatedJobs, NumSkippedByBaseline, TotalCandidates);

	OutJobList.Jobs    = MoveTemp(Jobs);
	return true;
}

} // namespace ASDTool
