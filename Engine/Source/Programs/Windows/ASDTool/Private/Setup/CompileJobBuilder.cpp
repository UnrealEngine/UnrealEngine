// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompileJobBuilder.h"
#include "Commands/ASDToolCommands.h"

#include "Compile/CompilerContext.h"
#include "Setup/ASDCompileJobList.h"
#include "Utils/ASDToolUtil.h"
#include "ASDFiles/SODBFile.h"
#include "CompileDiscovery.h"
#include "CompileInputs.h"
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

/** Compare dot-separated numeric versions component-wise. A prerelease suffix ("-preview") sorts
 *  below the same version without one; two suffixes on the same version compare as strings.
 *  Returns -1, 0, or 1. */
static int32 CompareVersionStrings(const FString& A, const FString& B)
{
	FString CoreA = A;
	FString CoreB = B;
	FString SuffixA;
	FString SuffixB;
	A.Split(TEXT("-"), &CoreA, &SuffixA);
	B.Split(TEXT("-"), &CoreB, &SuffixB);

	TArray<FString> PartsA;
	TArray<FString> PartsB;
	CoreA.ParseIntoArray(PartsA, TEXT("."));
	CoreB.ParseIntoArray(PartsB, TEXT("."));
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

	if (SuffixA.IsEmpty() != SuffixB.IsEmpty())
	{
		return SuffixA.IsEmpty() ? 1 : -1;
	}
	return FMath::Sign(SuffixA.Compare(SuffixB));
}

static FString MakeFamilyDriverKey(const FString& IHVName, const FString& CompilerVersion, const FString& AdapterFamily)
{
	return IHVName + TEXT("|") + CompilerVersion + TEXT("|") + AdapterFamily;
}

/** For each adapter family, select the Count newest stable versions that list it as eligible.
 *  Families supported only by older drivers (frozen in the store) keep their newest driver. Returns
 *  MakeFamilyDriverKey keys. Prerelease plugins never count towards Latest:N. */
static TSet<FString> ResolveLatestDriversPerFamily(const TArray<FCompilerPlugin>& Plugins, int32 Count)
{
	TMap<FString, TArray<const FCompilerPlugin*>> PluginsPerFamily;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		if (Plugin.bPrerelease)
		{
			continue;
		}
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			PluginsPerFamily.FindOrAdd(Family.Name).AddUnique(&Plugin);
		}
	}

	TSet<FString> Selected;
	PluginsPerFamily.KeySort(TLess<FString>());
	for (TPair<FString, TArray<const FCompilerPlugin*>>& Pair : PluginsPerFamily)
	{
		Pair.Value.Sort([](const FCompilerPlugin& A, const FCompilerPlugin& B)
		{
			const int32 Comparison = CompareVersionStrings(A.CompilerVersion, B.CompilerVersion);
			return Comparison != 0 ? Comparison > 0 : A.CompilerVersion.Compare(B.CompilerVersion) > 0;
		});
		Pair.Value.SetNum(FMath::Min(Count, Pair.Value.Num()));

		TArray<FString> Versions;
		for (const FCompilerPlugin* Plugin : Pair.Value)
		{
			Selected.Add(MakeFamilyDriverKey(Plugin->IHVName, Plugin->CompilerVersion, Pair.Key));
			Versions.Add(Plugin->CompilerVersion);
		}
		UE_LOGF(LogASDTool, Verbose, "Latest:%d for %ls: %ls", Count, *Pair.Key, *FString::Join(Versions, TEXT(", ")));
	}
	UE_LOGF(LogASDTool, Display, "Latest:%d selected %d family/driver pair(s) across %d families (-LogCmds=\"LogASDTool Verbose\" lists them).",
		Count, Selected.Num(), PluginsPerFamily.Num());
	return Selected;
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
	// Preview plugins are loaded without the store and were asked for explicitly on the command
	// line, so the driver axis does not apply to them; only the family axis does.
	const bool bPreviewMode = Plugins.ContainsByPredicate([](const FCompilerPlugin& Plugin)
	{
		return Plugin.bPreview;
	});
	const EASDAxisMode DriverVersionMode = bPreviewMode ? EASDAxisMode::NoFilter : Profile.DriverVersionMode;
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
	TSet<FString> LatestFamilyDrivers;
	if (DriverVersionMode != EASDAxisMode::NoFilter)
	{
		if (LatestCount > 0)
		{
			LatestFamilyDrivers = ResolveLatestDriversPerFamily(Plugins, LatestCount);
		}
		LogUnknownDriverVersions(Plugins, DriverFilter, Profile.Name);
	}

	// TODO: ABI-range-aware filtering.
	Jobs.RemoveAll([&Profile, DriverVersionMode, &FamilyFilter, &DriverFilter, &LatestFamilyDrivers](const FASDCompileJobItem& Job)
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

		const bool bMatchesDriver = DriverFilter.Contains(Job.CompilerVersion)
			|| LatestFamilyDrivers.Contains(MakeFamilyDriverKey(Job.IHV, Job.CompilerVersion, Job.AdapterFamily));
		if (DriverVersionMode == EASDAxisMode::Supported)
		{
			if (!bMatchesDriver)
			{
				return true;
			}
		}
		else if (DriverVersionMode == EASDAxisMode::Excluded)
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
	if (DiscoverAndEnumeratePlugins(OutEffectiveSetup.PluginDir, OutEffectiveSetup.PreviewPluginDirs, OutPlugins) != 0)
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

/** Read and validate a baseline manifest. OutDigest hashes the exact bytes read so upload can
 *  verify it publishes against the same baseline. */
static bool LoadBaselineManifest(
	const FString& ManifestPath,
	ASDCore::FASDPSDBManifest& OutManifest,
	FIoHash& OutDigest,
	FString& OutError)
{
	TArray<uint8> ManifestData;
	if (!FFileHelper::LoadFileToArray(ManifestData, *ManifestPath))
	{
		OutError = FString::Printf(TEXT("Could not read existing manifest '%s'."), *ManifestPath);
		return false;
	}
	OutDigest = FIoHash::HashBuffer(ManifestData.GetData(), ManifestData.Num());

	// A schema mismatch means an older tool wrote this manifest; it needs a clean full compile.
	if (!ASDCore::ParseASDPSDBManifest(ManifestData, OutManifest, OutError))
	{
		OutError = FString::Printf(TEXT("Existing manifest '%s' is not a usable baseline: %s. If an older tool published it, run a clean full compile."),
			*ManifestPath, *OutError);
		return false;
	}

	if (OutManifest.Identity.AppName.TrimStartAndEnd().IsEmpty()
		|| OutManifest.Identity.ExeFilename.TrimStartAndEnd().IsEmpty()
		|| OutManifest.Identity.EngineName.TrimStartAndEnd().IsEmpty())
	{
		OutError = TEXT("Baseline manifest has incomplete application identity: appName, exeFilename and engineName must not be blank.");
		return false;
	}

	if (OutManifest.SODBId.IsZero())
	{
		OutError = TEXT("An incremental baseline must identify its source SODB; an empty delta is not a baseline.");
		return false;
	}
	return true;
}

/** Hash the uncompressed SODB, matching the id the compile pipeline records. Decompresses a
 *  compressed input in place. */
static bool HashSODB(const FString& SODBFile, FIoHash& OutSODBId, FString& OutError)
{
	if (!ASDCore::DecompressFileInPlace(SODBFile, ASDCore::SODBCompressedMagic))
	{
		OutError = FString::Printf(TEXT("Could not decompress SODB '%s'."), *SODBFile);
		return false;
	}

	int64 SODBSize = 0;
	if (!ASDCore::HashFileContents(SODBFile, OutSODBId, SODBSize))
	{
		OutError = FString::Printf(TEXT("Could not hash SODB '%s'."), *SODBFile);
		return false;
	}
	return true;
}

/** Stamp every job with its compile identity (SODB, DLL hashes, resolved profile version) and
 *  group the jobs by (family, ABI). OutGroups is sorted by family then ABI. */
static bool BuildCompileGroups(
	TArray<FASDCompileJobItem>& Jobs,
	const FApplicationDesc& AppDesc,
	const FIoHash& SODBId,
	TArray<FASDPublishPlanGroup>& OutGroups,
	FString& OutError)
{
	const FString CompilerDll = FindAgilitySDKFile(TEXT("D3D12StateObjectCompiler.dll"));
	FIoHash CompilerDllHash;
	int64 FileSize = 0;
	if (CompilerDll.IsEmpty() || !ASDCore::HashFileContents(CompilerDll, CompilerDllHash, FileSize))
	{
		OutError = FString::Printf(TEXT("Could not find or hash D3D12StateObjectCompiler.dll ('%s')."), *CompilerDll);
		return false;
	}

	TMap<FString, FIoHash> PluginDllHashes;
	TMap<FString, uint64> ProfileVersions;
	TMap<FString, TArray<int32>> GroupJobIndices;
	for (int32 JobIndex = 0; JobIndex < Jobs.Num(); ++JobIndex)
	{
		FASDCompileJobItem& Job = Jobs[JobIndex];
		Job.SODBId = SODBId;
		Job.CompilerDllHash = CompilerDllHash;

		if (const FIoHash* CachedHash = PluginDllHashes.Find(Job.PluginDLL))
		{
			Job.PluginDllHash = *CachedHash;
		}
		else
		{
			if (!ASDCore::HashFileContents(Job.PluginDLL, Job.PluginDllHash, FileSize))
			{
				OutError = FString::Printf(TEXT("Could not hash compiler plugin '%s'."), *Job.PluginDLL);
				return false;
			}
			PluginDllHashes.Add(Job.PluginDLL, Job.PluginDllHash);
		}

		const FString ProfileKey = Job.PluginDLL + TEXT("|") + MakePSDBGroupKey(Job.AdapterFamily, Job.ABI);
		if (const uint64* CachedVersion = ProfileVersions.Find(ProfileKey))
		{
			Job.AppProfileVersion = *CachedVersion;
		}
		else
		{
			FString ProfileError;
			if (!QueryApplicationProfileVersion(Job, AppDesc, Job.AppProfileVersion, ProfileError))
			{
				OutError = FString::Printf(TEXT("Application profile query failed for %s abi %llu: %s"),
					*Job.AdapterFamily, Job.ABI, *ProfileError);
				return false;
			}
			ProfileVersions.Add(ProfileKey, Job.AppProfileVersion);
		}

		GroupJobIndices.FindOrAdd(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI)).Add(JobIndex);
	}

	for (const TPair<FString, TArray<int32>>& GroupPair : GroupJobIndices)
	{
		const FASDCompileJobItem& First = Jobs[GroupPair.Value[0]];

		FCompileInputsDesc Desc;
		Desc.IHV = First.IHV;
		Desc.AdapterFamily = First.AdapterFamily;
		Desc.ABI = First.ABI;
		Desc.CompilerVersion = First.CompilerVersion;
		Desc.PluginDllHash = First.PluginDllHash;
		Desc.CompilerDllHash = First.CompilerDllHash;
		Desc.AppProfileVersion = First.AppProfileVersion;
		Desc.Identity = AppDesc;

		TSet<FString> OutputNames;
		auto AddOutput = [&Desc, &OutputNames, &OutError, &First](const FString& Name, const FString& SODBName, const FIoHash& OutputSODBId)
		{
			bool bAlreadyPresent = false;
			OutputNames.Add(Name.ToLower(), &bAlreadyPresent);
			if (bAlreadyPresent)
			{
				OutError = FString::Printf(TEXT("Group %s abi %llu has duplicate output '%s'."),
					*First.AdapterFamily, First.ABI, *Name);
				return false;
			}
			Desc.Outputs.Add({ Name, SODBName, OutputSODBId });
			return true;
		};

		for (const int32 JobIndex : GroupPair.Value)
		{
			const FASDCompileJobItem& Job = Jobs[JobIndex];
			if (Job.IHV != First.IHV || Job.CompilerVersion != First.CompilerVersion || Job.PluginDLL != First.PluginDLL)
			{
				OutError = FString::Printf(TEXT("Group %s abi %llu mixes compilers '%s' and '%s'."),
					*First.AdapterFamily, First.ABI, *First.PluginDLL, *Job.PluginDLL);
				return false;
			}
			if (!AddOutput(FPaths::GetCleanFilename(Job.OutputPath), Job.SODBName, Job.SODBId))
			{
				return false;
			}
		}

		FASDPublishPlanGroup& Group = OutGroups.AddDefaulted_GetRef();
		Group.AdapterFamily = First.AdapterFamily;
		Group.ABI = First.ABI;
		Group.CompileInputsId = ComputeCompileInputsId(Desc);
		Group.CompilerVersion = First.CompilerVersion;
		for (const FCompileInputsOutput& Output : Desc.Outputs)
		{
			Group.ExpectedOutputs.Add(Output.Name);
		}
		Group.ExpectedOutputs.Sort();

		for (const int32 JobIndex : GroupPair.Value)
		{
			Jobs[JobIndex].CompileInputsId = Group.CompileInputsId;
		}
	}

	OutGroups.Sort([](const FASDPublishPlanGroup& A, const FASDPublishPlanGroup& B)
	{
		const int32 FamilyOrder = A.AdapterFamily.Compare(B.AdapterFamily, ESearchCase::CaseSensitive);
		return FamilyOrder != 0 ? FamilyOrder < 0 : A.ABI < B.ABI;
	});
	return true;
}

/** True when the baseline entries hold exactly the expected output names (case-insensitive). */
static bool HasSameOutputNames(const TArray<const ASDCore::FASDPSDBManifestEntry*>& Entries, const TArray<FString>& ExpectedOutputs)
{
	TSet<FString> BaselineNames;
	for (const ASDCore::FASDPSDBManifestEntry* Entry : Entries)
	{
		BaselineNames.Add(ASDCore::GetASDPSDBLogicalFilename(*Entry).ToLower());
	}
	TSet<FString> ExpectedNames;
	for (const FString& Name : ExpectedOutputs)
	{
		ExpectedNames.Add(Name.ToLower());
	}
	return BaselineNames.Num() == Entries.Num() && BaselineNames.Num() == ExpectedNames.Num()
		&& BaselineNames.Includes(ExpectedNames);
}

/** Delivery all baseline payloads were published with. False when there are none or they mix. */
static bool TryGetBaselineDelivery(const ASDCore::FASDPSDBManifest& Baseline, ASDCore::EPSDBDelivery& OutDelivery)
{
	bool bHasPsdb = false;
	bool bHasBpt = false;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline.Files)
	{
		bHasPsdb |= Entry.Kind == ASDCore::EASDPSDBArtifactKind::Psdb;
		bHasBpt |= Entry.Kind == ASDCore::EASDPSDBArtifactKind::Bpt;
	}
	if (bHasPsdb == bHasBpt)
	{
		return false;
	}
	OutDelivery = bHasBpt ? ASDCore::EPSDBDelivery::Bpt : ASDCore::EPSDBDelivery::File;
	return true;
}

bool ValidateBaselineDelivery(
	const ASDCore::FASDPSDBManifest& Baseline,
	ASDCore::EPSDBDelivery Delivery,
	EASDPublishAction Action,
	FString& OutError)
{
	if (Action != EASDPublishAction::Update && Action != EASDPublishAction::NoOp)
	{
		return true;
	}
	const ASDCore::EASDPSDBArtifactKind RequestedKind = Delivery == ASDCore::EPSDBDelivery::Bpt
		? ASDCore::EASDPSDBArtifactKind::Bpt
		: ASDCore::EASDPSDBArtifactKind::Psdb;
	int32 NumMatching = 0;
	int32 NumOther = 0;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline.Files)
	{
		++(Entry.Kind == RequestedKind ? NumMatching : NumOther);
	}
	if (NumOther == 0)
	{
		return true;
	}
	const TCHAR* DeliveryName = ASDCore::GetPSDBDeliveryName(Delivery);
	OutError = NumMatching > 0
		? FString::Printf(TEXT("Baseline manifest mixes PSDB deliveries (%d of %d payload(s) not %s)."),
			NumOther, NumOther + NumMatching, DeliveryName)
		: FString::Printf(TEXT("Baseline manifest payloads were not published with %s delivery, which this run uses."),
			DeliveryName);
	OutError += TEXT(" Changing the PSDB delivery needs a clean full compile or a new SODB.");
	return false;
}

bool DecidePublishPlan(
	const TArray<FASDPublishPlanGroup>& Groups,
	const ASDCore::FASDPSDBManifest* Baseline,
	const FIoHash& SODBId,
	bool bRequireSameSODB,
	bool bAllowCoverageLoss,
	FASDPublishPlan& OutPlan,
	FString& OutError)
{
	OutPlan = FASDPublishPlan();
	OutPlan.SODBId = SODBId;

	if (Baseline == nullptr)
	{
		OutPlan.Action = EASDPublishAction::Initial;
		OutPlan.Groups = Groups;
		return true;
	}

	if (Baseline->SODBId != SODBId)
	{
		if (bRequireSameSODB)
		{
			OutError = FString::Printf(TEXT("SODB hash '%s' does not match existing manifest SODB ID '%s' (-RequireSameSODB)."),
				*LexToString(SODBId), *LexToString(Baseline->SODBId));
			return false;
		}

		TSet<FString> NewPairs;
		for (const FASDPublishPlanGroup& Group : Groups)
		{
			NewPairs.Add(MakePSDBGroupKey(Group.AdapterFamily, Group.ABI));
		}
		TSet<FString> LostPairs;
		for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline->Files)
		{
			const FString Key = MakePSDBGroupKey(Entry.AdapterFamily, Entry.ABI);
			if (!NewPairs.Contains(Key))
			{
				LostPairs.Add(Key);
			}
		}
		if (!LostPairs.IsEmpty())
		{
			TArray<FString> SortedLostPairs = LostPairs.Array();
			SortedLostPairs.Sort();
			const FString Message = FString::Printf(
				TEXT("New SODB replaces the baseline but this run does not cover %d baseline (family|abi) pair(s): %s"),
				SortedLostPairs.Num(), *FString::Join(SortedLostPairs, TEXT(", ")));
			if (!bAllowCoverageLoss)
			{
				OutError = Message + TEXT(". Pass -AllowCoverageLoss to accept.");
				return false;
			}
			UE_LOGF(LogASDTool, Warning, "%ls (allowed by -AllowCoverageLoss)", *Message);
		}

		OutPlan.Action = EASDPublishAction::Replace;
		OutPlan.Groups = Groups;
		return true;
	}

	TMap<FString, TArray<const ASDCore::FASDPSDBManifestEntry*>> BaselineGroups;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline->Files)
	{
		BaselineGroups.FindOrAdd(MakePSDBGroupKey(Entry.AdapterFamily, Entry.ABI)).Add(&Entry);
	}

	for (const FASDPublishPlanGroup& Group : Groups)
	{
		const TArray<const ASDCore::FASDPSDBManifestEntry*>* Entries = BaselineGroups.Find(MakePSDBGroupKey(Group.AdapterFamily, Group.ABI));
		if (Entries == nullptr)
		{
			UE_LOGF(LogASDTool, Display, "  %ls abi %llu: compile (not in baseline)", *Group.AdapterFamily, Group.ABI);
			OutPlan.Groups.Add(Group);
			continue;
		}

		bool bSameInputs = true;
		const ASDCore::FASDPSDBManifestEntry* NewerCompilerEntry = nullptr;
		for (const ASDCore::FASDPSDBManifestEntry* Entry : *Entries)
		{
			bSameInputs &= Entry->CompileInputsId == Group.CompileInputsId;
			if (!Entry->CompilerVersion.IsEmpty() && CompareVersionStrings(Entry->CompilerVersion, Group.CompilerVersion) > 0)
			{
				NewerCompilerEntry = Entry;
			}
		}

		if (bSameInputs && HasSameOutputNames(*Entries, Group.ExpectedOutputs))
		{
			UE_LOGF(LogASDTool, Display, "  %ls abi %llu: skip (baseline current)", *Group.AdapterFamily, Group.ABI);
		}
		else if (NewerCompilerEntry != nullptr)
		{
			UE_LOGF(LogASDTool, Warning,
				"  %ls abi %llu: skip (baseline built by newer compiler %ls than %ls; driver downgrade)",
				*Group.AdapterFamily, Group.ABI, *NewerCompilerEntry->CompilerVersion, *Group.CompilerVersion);
		}
		else
		{
			UE_LOGF(LogASDTool, Display, "  %ls abi %llu: compile (replaces stale baseline group)", *Group.AdapterFamily, Group.ABI);
			OutPlan.Groups.Add(Group);
		}
	}

	OutPlan.Action = OutPlan.Groups.IsEmpty() ? EASDPublishAction::NoOp : EASDPublishAction::Update;
	return true;
}

/** Prerelease store versions are opt-in: compiled only when the profile's SupportedDriverVersions
 *  names the exact version. */
static bool ShouldCompilePlugin(const FCompilerPlugin& Plugin, const TOptional<FASDCompileProfile>& Profile)
{
	if (!Plugin.bPrerelease)
	{
		return true;
	}
	return Profile.IsSet()
		&& Profile->DriverVersionMode == EASDAxisMode::Supported
		&& Profile->DriverVersionList.Contains(Plugin.CompilerVersion);
}

bool ResolveCompileApplicationDesc(
	const FString& SODBPath,
	const FIoHash& SODBId,
	const ASDCore::FASDPSDBManifest* Baseline,
	const FString& ExePath,
	FApplicationDesc& OutDesc,
	FString& OutError)
{
	OutDesc = FApplicationDesc();
	OutError.Reset();
	if (Baseline && Baseline->SODBId == SODBId)
	{
		OutDesc = Baseline->Identity;
	}
	else
	{
		FSODBFactory Factory;
		if (!Factory.Initialize())
		{
			OutError = TEXT("Cannot initialize D3D12 to read the original SODB application identity.");
			return false;
		}
		FD3D12SODBFile SODB;
		SODB.SetFactory(&Factory);
		if (!SODB.Open(SODBPath, ESODBOpenMode::Read))
		{
			OutError = FString::Printf(TEXT("Cannot open SODB '%s' to read the original application identity."), *SODBPath);
			return false;
		}
		if (!SODB.ReadApplicationDesc(OutDesc, OutError))
		{
			return false;
		}
		UE_LOGF(LogASDTool, Display, "Using SODB identity: app='%ls', exe='%ls', engine='%ls', appVersion=%llu, engineVersion=%llu",
			*OutDesc.AppName, *OutDesc.ExeFilename, *OutDesc.EngineName, OutDesc.AppVersion, OutDesc.EngineVersion);
	}
	OutDesc.ExePath = ExePath;
	return true;
}

bool BuildCompileJobList(const FBuildCompileJobListParams& Params, FASDCompileJobList& OutJobList, FASDPublishPlan& OutPlan, FString& OutError)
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
	TArray<FASDCompileJobItem> Jobs;
	for (const FCompilerPlugin& Plugin : Plugins)
	{
		if (!ShouldCompilePlugin(Plugin, Profile))
		{
			UE_LOGF(LogASDTool, Display, "Skipping prerelease %ls/%ls (pin it in the profile's SupportedDriverVersions to compile it).",
				*Plugin.IHVName, *Plugin.CompilerVersion);
			continue;
		}
		for (const FAdapterFamily& Family : Plugin.Families)
		{
			TotalCandidates += Family.ABIVersions.Num() * SODBFiles.Num();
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

	// The manifest carries one SODB id; the compile pipeline rejects mixed ids too.
	if (SODBFiles.Num() != 1)
	{
		OutError = FString::Printf(TEXT("Expected exactly one SODB input, found %d at '%s'."),
			SODBFiles.Num(), *EffectiveSetup.SODBPath);
		return false;
	}
	FIoHash SODBId;
	if (!HashSODB(SODBFiles[0], SODBId, OutError))
	{
		return false;
	}

	TOptional<ASDCore::FASDPSDBManifest> Baseline;
	FIoHash BaselineDigest;
	if (!EffectiveSetup.ExistingManifestPath.IsEmpty())
	{
		if (!LoadBaselineManifest(EffectiveSetup.ExistingManifestPath, Baseline.Emplace(), BaselineDigest, OutError))
		{
			return false;
		}
		if (!EffectiveSetup.bDeliveryGiven && TryGetBaselineDelivery(*Baseline, EffectiveSetup.Delivery))
		{
			UE_LOGF(LogASDTool, Display, "Using the baseline manifest's PSDB delivery: %ls.",
				ASDCore::GetPSDBDeliveryName(EffectiveSetup.Delivery));
		}
	}

	// Resolve before hashing compile inputs or querying driver profiles; the tool may be from a later build.
	FApplicationDesc AppDesc;
	if (!ResolveCompileApplicationDesc(SODBFiles[0], SODBId, Baseline.GetPtrOrNull(), EffectiveSetup.AppDesc.ExePath, AppDesc, OutError))
	{
		return false;
	}

	TArray<FASDPublishPlanGroup> Groups;
	if (!BuildCompileGroups(Jobs, AppDesc, SODBId, Groups, OutError))
	{
		return false;
	}

	if (!DecidePublishPlan(Groups, Baseline.GetPtrOrNull(), SODBId, EffectiveSetup.bRequireSameSODB,
		EffectiveSetup.bAllowCoverageLoss, OutPlan, OutError))
	{
		return false;
	}
	if (Baseline.IsSet() && !ValidateBaselineDelivery(*Baseline, EffectiveSetup.Delivery, OutPlan.Action, OutError))
	{
		return false;
	}
	OutPlan.BaselineDigest = BaselineDigest;

	TSet<FString> PlannedGroupKeys;
	for (const FASDPublishPlanGroup& Group : OutPlan.Groups)
	{
		PlannedGroupKeys.Add(MakePSDBGroupKey(Group.AdapterFamily, Group.ABI));
	}
	const int32 JobsBeforePlan = Jobs.Num();
	Jobs.RemoveAll([&PlannedGroupKeys](const FASDCompileJobItem& Job)
	{
		return !PlannedGroupKeys.Contains(MakePSDBGroupKey(Job.AdapterFamily, Job.ABI));
	});

	UE_LOGF(LogASDTool, Display,
		"Publish action %ls: %d of %d group(s) to compile. Compile jobs to run: %d  (filtered %d, deduplicated %d, skipped by baseline %d, of %d candidates)",
		PublishActionToString(OutPlan.Action), OutPlan.Groups.Num(), Groups.Num(),
		Jobs.Num(), NumFilteredJobs, NumDeduplicatedJobs, JobsBeforePlan - Jobs.Num(), TotalCandidates);

	OutJobList.AppDesc = AppDesc;
	OutJobList.Delivery = EffectiveSetup.Delivery;
	OutJobList.Jobs = MoveTemp(Jobs);
	return true;
}

} // namespace ASDTool
