// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileJobBuilder.h"
#include "Commands/ASDToolCommands.h"   // LogASDTool

#include "ASDCompileJobList.h"
#include "CompileDiscovery.h"
#include "CompileProfile.h"

#include "HAL/FileManager.h"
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

	FString SafeFamilyName = Family.Name;
	SafeFamilyName.ReplaceCharInline(TCHAR(':'), TCHAR('_'));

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

static const TCHAR* LatestToken = TEXT("Latest");

/** Compare dot-separated numeric versions component-wise. Returns -1, 0, or 1. */
static int32 CompareVersionStrings(const FString& A, const FString& B)
{
	TArray<FString> PartsA;
	TArray<FString> PartsB;
	A.ParseIntoArray(PartsA, TEXT("."));
	B.ParseIntoArray(PartsB, TEXT("."));
	const int32 Count = FMath::Max(PartsA.Num(), PartsB.Num());
	for (int32 i = 0; i < Count; ++i)
	{
		const uint64 NA = (i < PartsA.Num()) ? FCString::Strtoui64(*PartsA[i], nullptr, 10) : 0;
		const uint64 NB = (i < PartsB.Num()) ? FCString::Strtoui64(*PartsB[i], nullptr, 10) : 0;
		if (NA < NB) return -1;
		if (NA > NB) return  1;
	}
	return 0;
}

/** Resolve the "Latest" token to the newest CompilerVersion per IHV. */
static TSet<FString> ResolveLatestDriverVersions(const TArray<FCompilerPlugin>& Plugins)
{
	TMap<FString, FString> LatestPerIHV;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		FString* Existing = LatestPerIHV.Find(Plugin.IHVName);
		if (Existing == nullptr || CompareVersionStrings(Plugin.CompilerVersion, *Existing) > 0)
		{
			LatestPerIHV.Add(Plugin.IHVName, Plugin.CompilerVersion);
		}
	}

	TSet<FString> Result;
	for (const TPair<FString, FString>& Pair : LatestPerIHV)
	{
		Result.Add(Pair.Value);
	}
	return Result;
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
static bool ApplyCompileProfile(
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
	bool bDriverHasLatestToken = false;
	for (const FString& Entry : Profile.DriverVersionList)
	{
		if (Entry.Equals(LatestToken, ESearchCase::IgnoreCase))
		{
			bDriverHasLatestToken = true;
		}
		else
		{
			DriverFilter.Add(Entry);
		}
	}
	if (bDriverHasLatestToken)
	{
		TSet<FString> Latest = ResolveLatestDriverVersions(Plugins);
		DriverFilter.Append(Latest.Array());
	}
	if (Profile.DriverVersionMode != EASDAxisMode::NoFilter)
	{
		LogUnknownDriverVersions(Plugins, DriverFilter, Profile.Name);
	}

	// TODO: ABI-range-aware filtering.
	Jobs.RemoveAll([&](const FASDCompileJobItem& Job)
	{
		if (Profile.AdapterFamilyMode == EASDAxisMode::Supported)
		{
			if (!FamilyFilter.Contains(Job.AdapterFamily)) return true;
		}
		else if (Profile.AdapterFamilyMode == EASDAxisMode::Excluded)
		{
			if (FamilyFilter.Contains(Job.AdapterFamily))  return true;
		}

		if (Profile.DriverVersionMode == EASDAxisMode::Supported)
		{
			if (!DriverFilter.Contains(Job.CompilerVersion)) return true;
		}
		else if (Profile.DriverVersionMode == EASDAxisMode::Excluded)
		{
			if (DriverFilter.Contains(Job.CompilerVersion))  return true;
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

	if (Jobs.IsEmpty())
	{
		OutError = TEXT("No compile jobs produced. Check filters against discovered plugins.");
		return false;
	}

	const int32 NumSkipped = TotalCandidates - Jobs.Num();
	UE_LOGF(LogASDTool, Display, "Compile jobs to run: %d  (skipped %d of %d candidates)",
		Jobs.Num(), NumSkipped, TotalCandidates);

	// Application identity flows straight through from the caller (parsed once in ASDMain).
	OutJobList.AppDesc = EffectiveSetup.AppDesc;
	OutJobList.Jobs    = MoveTemp(Jobs);
	return true;
}

} // namespace ASDTool
