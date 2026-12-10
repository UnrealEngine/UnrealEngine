// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Commands/ASDToolCommands.h"

#include "Compile/CompilePipeline.h"  
#include "Publish/OnDemandExport.h"
#include "Publish/PSDBUpload.h"
#include "Setup/ASDPublishPlan.h"
#include "Setup/CompileJobBuilder.h"  

#include "ASDPSDBManifest.h"
#include "ASDUtils.h"

#include "Setup/ASDCompileJobList.h"
#include "Utils/ASDShaderIndex.h"
#include "Utils/ASDToolUtil.h"        
#include "ASDFiles/SODBFile.h"  
#include "ASDFiles/PSDBFile.h"  

#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/StringBuilder.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "S3/S3Client.h"

namespace ASDTool
{	

/** Reads -PSDBDelivery= into InOutDelivery when given. False (logged) for an unknown value. */
static bool ParseDeliveryArg(const TCHAR* CmdLine, const TCHAR* CommandLabel, ASDCore::EPSDBDelivery& InOutDelivery, bool& bOutGiven)
{
	FString DeliveryText;
	bOutGiven = FParse::Value(CmdLine, TEXT("-PSDBDelivery="), DeliveryText);
	if (bOutGiven && !ASDCore::ParsePSDBDelivery(DeliveryText, InOutDelivery))
	{
		UE_LOGF(LogASDTool, Error, "%ls: unknown -PSDBDelivery=%ls (expected File or BPT)", CommandLabel, *DeliveryText);
		return false;
	}
	return true;
}

bool ValidateBptManifestPathArg(bool bBptDelivery, bool bHasManifestPathArg, FString& OutError)
{
	if (bBptDelivery && !bHasManifestPathArg)
	{
		OutError = TEXT("BPT delivery requires an explicit -ManifestPath=");
		return false;
	}
	return true;
}

/** Reads the install-on-demand libraries of a version 2 library assignment, by name. A version 1 assignment has no
 *  shader groups, so it returns true with an empty map and libraries fall back to file/BPT delivery. False (logged)
 *  when the file does not read, a library is Global or has no shader groups, or two libraries share a code container. */
static bool LoadOnDemandLibraries(const FString& Path, const TCHAR* CommandLabel, TMap<FString, ShaderIndex::FLibraryAssignment>& OutLibraries)
{
	OutLibraries.Reset();
	FString FormatAndPlatform;
	TArray<ShaderIndex::FLibraryAssignment> AssignedLibraries;
	FString AssignmentError;
	int32 AssignmentVersion = 0;
	if (!ShaderIndex::LoadLibraryAssignment(Path, FormatAndPlatform, AssignedLibraries, AssignmentError, &AssignmentVersion))
	{
		UE_LOGF(LogASDTool, Error, "%ls: -LibraryAssignment: %ls", CommandLabel, *AssignmentError);
		return false;
	}
	if (AssignmentVersion < ShaderIndex::LibraryAssignmentGroupsVersion)
	{
		UE_LOGF(LogASDTool, Display, "%ls: -LibraryAssignment is version %d (no shader groups); falling back to standard PSDB/BPT delivery",
			CommandLabel, AssignmentVersion);
		return true;
	}
	// The ASD container is named after the library's code container (GetOnDemandContainerName)
	TMap<FString, FString> LibraryByCodeContainer;
	for (ShaderIndex::FLibraryAssignment& Library : AssignedLibraries)
	{
		if (!Library.bIsIAD)
		{
			continue;
		}
		if (Library.bIsGlobal)
		{
			// Global shaders compile into the default group, so they would be in no container
			UE_LOGF(LogASDTool, Error, "%ls: -LibraryAssignment: install-on-demand library '%ls' is Global", CommandLabel, *Library.Name);
			return false;
		}
		if (Library.Groups.IsEmpty() && !Library.Shaders.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "%ls: -LibraryAssignment: install-on-demand library '%ls' has no shader groups (version 1 assignment?)", CommandLabel, *Library.Name);
			return false;
		}
		if (const FString* Other = LibraryByCodeContainer.Find(Library.CodeContainer))
		{
			UE_LOGF(LogASDTool, Error, "%ls: -LibraryAssignment: install-on-demand libraries '%ls' and '%ls' share code container '%ls', so their ASD containers would have the same name",
				CommandLabel, **Other, *Library.Name, *Library.CodeContainer);
			return false;
		}
		LibraryByCodeContainer.Add(Library.CodeContainer, Library.Name);
		const FString Name = Library.Name;
		OutLibraries.Add(Name, MoveTemp(Library));
	}
	UE_LOGF(LogASDTool, Display, "%ls: %d install-on-demand libraries (%ls)", CommandLabel, OutLibraries.Num(), *FormatAndPlatform);
	return true;
}

//--------------------------------------------------------------------------------------------------
// Shared helper: parse command-line args into FBuildCompileJobListParams.
// Returns false on missing required fields (SODBPath, OutputDir, PluginDir or PreviewPlugin) or an
// empty -PreviewPlugin list, and logs an error prefixed with CommandLabel.
//--------------------------------------------------------------------------------------------------
static bool ParseBuildJobListParams(const TCHAR* CmdLine, FBuildCompileJobListParams& OutParams,
	const ASDCore::FApplicationDesc& AppDesc, const TCHAR* CommandLabel)
{
	OutParams.AppDesc = AppDesc;

	FParse::Value(CmdLine, TEXT("-SODBPath="),           OutParams.SODBPath);
	FParse::Value(CmdLine, TEXT("-OutputDir="),          OutParams.OutputDir);
	FParse::Value(CmdLine, TEXT("-PluginDir="),          OutParams.PluginDir);
	// Do not stop on ',' or ')': they are valid in folder paths, and ';' separates the entries.
	FString PreviewPlugins;
	if (FParse::Value(CmdLine, TEXT("-PreviewPlugin="), PreviewPlugins, /*bShouldStopOnSeparator*/ false))
	{
		PreviewPlugins.ParseIntoArray(OutParams.PreviewPluginDirs, TEXT(";"));
		for (FString& PreviewPluginDir : OutParams.PreviewPluginDirs)
		{
			PreviewPluginDir.TrimStartAndEndInline();
		}
		OutParams.PreviewPluginDirs.RemoveAll([](const FString& PreviewPluginDir)
		{
			return PreviewPluginDir.IsEmpty();
		});
		// An explicit but empty preview request must not fall back to compiling the store.
		if (OutParams.PreviewPluginDirs.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "%ls: -PreviewPlugin= names no folder", CommandLabel);
			return false;
		}
	}
	FParse::Value(CmdLine, TEXT("-AdapterFamily="),      OutParams.AdapterFamily);
	FParse::Value(CmdLine, TEXT("-ABI="),                OutParams.ABI);
	FParse::Value(CmdLine, TEXT("-CompileProfileFile="), OutParams.CompileProfileFile);
	FParse::Value(CmdLine, TEXT("-Profile="),            OutParams.ProfileName);
	FParse::Value(CmdLine, TEXT("-ExistingManifest="),   OutParams.ExistingManifestPath);
	FParse::Value(CmdLine, TEXT("-ExistingManifestDir="), OutParams.ExistingManifestDir);
	OutParams.bPerLibrary = FParse::Param(CmdLine, TEXT("PerLibrary"));
	OutParams.bLocalAdapter = FParse::Param(CmdLine, TEXT("LocalAdapter"));
	OutParams.bRequireSameSODB = FParse::Param(CmdLine, TEXT("RequireSameSODB"));
	OutParams.bAllowCoverageLoss = FParse::Param(CmdLine, TEXT("AllowCoverageLoss"));

	if (!ParseDeliveryArg(CmdLine, CommandLabel, OutParams.Delivery, OutParams.bDeliveryGiven))
	{
		return false;
	}

	if (OutParams.SODBPath.IsEmpty() || OutParams.OutputDir.IsEmpty()
		|| (OutParams.PluginDir.IsEmpty() && OutParams.PreviewPluginDirs.IsEmpty()))
	{
		UE_LOGF(LogASDTool, Error, "%ls: -SODBPath, -OutputDir and -PluginDir (or -PreviewPlugin) are required", CommandLabel);
		return false;
	}
	if (OutParams.bPerLibrary ? !OutParams.ExistingManifestPath.IsEmpty() : !OutParams.ExistingManifestDir.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "%ls: -PerLibrary takes baselines from -ExistingManifestDir=; without it use -ExistingManifest=", CommandLabel);
		return false;
	}

	FString LibraryAssignmentPath;
	if (FParse::Value(CmdLine, TEXT("-LibraryAssignment="), LibraryAssignmentPath, /*bShouldStopOnSeparator*/ false) && !LibraryAssignmentPath.IsEmpty())
	{
		if (!OutParams.bPerLibrary)
		{
			UE_LOGF(LogASDTool, Error, "%ls: -LibraryAssignment= needs -PerLibrary", CommandLabel);
			return false;
		}
		TMap<FString, ShaderIndex::FLibraryAssignment> OnDemandLibraries;
		if (!LoadOnDemandLibraries(LibraryAssignmentPath, CommandLabel, OnDemandLibraries))
		{
			return false;
		}
		for (const TPair<FString, ShaderIndex::FLibraryAssignment>& Library : OnDemandLibraries)
		{
			OutParams.OnDemandInputsIds.Add(Library.Key, OnDemandExport::ComputeOnDemandInputsId(Library.Value));
		}
	}
	return true;
}

// ================================================================================================
// downloadmanifest -- download and validate a published PSDB manifest from S3 to a local file.
// ================================================================================================
static void PrintDownloadManifestUsage()
{
	UE_LOGF(LogASDTool, Display, "downloadmanifest: download and validate a published PSDB manifest from S3");
	UE_LOGF(LogASDTool, Display, "Required:");
	UE_LOGF(LogASDTool, Display, "    -Bucket=<bucket>            S3 bucket name");
	UE_LOGF(LogASDTool, Display, "    -UploadPath=<prefix>        S3 object prefix holding manifest.json");
	UE_LOGF(LogASDTool, Display, "    -Region=<region>            AWS region");
	UE_LOGF(LogASDTool, Display, "    -CredentialsFile=<path>     AWS shared-credentials file");
	UE_LOGF(LogASDTool, Display, "    -CredentialsProfile=<name>  Profile in the credentials file");
	UE_LOGF(LogASDTool, Display, "    -OutputFile=<path>          Local output manifest path");
	UE_LOGF(LogASDTool, Display, "Optional:");
	UE_LOGF(LogASDTool, Display, "    -AllowMissing              Write JSON null if S3 confirms no manifest exists");
}

struct FDownloadManifestArgs
{
	FString Bucket;
	FString UploadPath;
	FString Region;
	FString CredentialsFile;
	FString CredentialsProfile;
	FString OutputFile;
	bool bAllowMissing = false;
};

static bool ParseDownloadManifestArgs(const TCHAR* CmdLine, FDownloadManifestArgs& OutArgs)
{
	FParse::Value(CmdLine, TEXT("-Bucket="),             OutArgs.Bucket);
	FParse::Value(CmdLine, TEXT("-UploadPath="),         OutArgs.UploadPath);
	FParse::Value(CmdLine, TEXT("-Region="),             OutArgs.Region);
	FParse::Value(CmdLine, TEXT("-CredentialsFile="),    OutArgs.CredentialsFile);
	FParse::Value(CmdLine, TEXT("-CredentialsProfile="), OutArgs.CredentialsProfile);
	FParse::Value(CmdLine, TEXT("-OutputFile="),         OutArgs.OutputFile);
	OutArgs.bAllowMissing = FParse::Param(CmdLine, TEXT("AllowMissing"));

	// Same normalization as uploadpsdbs, so both commands address the same manifest key.
	OutArgs.UploadPath.RemoveFromStart(TEXT("/"));
	OutArgs.UploadPath.RemoveFromEnd(TEXT("/"));

	if (OutArgs.Bucket.IsEmpty() || OutArgs.UploadPath.IsEmpty() || OutArgs.Region.IsEmpty()
		|| OutArgs.CredentialsFile.IsEmpty() || OutArgs.CredentialsProfile.IsEmpty() || OutArgs.OutputFile.IsEmpty())
	{
		PrintDownloadManifestUsage();
		UE_LOGF(LogASDTool, Error,
			"downloadmanifest: -Bucket, -UploadPath, -Region, -CredentialsFile, -CredentialsProfile and -OutputFile are required");
		return false;
	}

	OutArgs.OutputFile = FPaths::ConvertRelativePathToFull(OutArgs.OutputFile);
	return true;
}

int32 DownloadManifest()
{
	const TCHAR* CmdLine = FCommandLine::Get();
	if (FParse::Param(CmdLine, TEXT("h")) || FParse::Param(CmdLine, TEXT("help")))
	{
		PrintDownloadManifestUsage();
		return 0;
	}

	FDownloadManifestArgs Args;
	if (!ParseDownloadManifestArgs(CmdLine, Args))
	{
		return 1;
	}

	UE::FS3ClientCredentials Credentials;
	if (!LoadS3Credentials(Args.CredentialsFile, Args.CredentialsProfile, TEXT("downloadmanifest"), Credentials))
	{
		return 1;
	}

	// Read the origin, not the CDN: a cached CDN copy can be stale or a cached 404.
	UE::FS3ClientConfig Config;
	Config.Region = Args.Region;
	UE::FS3Client Client(Config, Credentials);

	const FString ManifestKey = Args.UploadPath / TEXT("manifest.json");
	const UE::FS3GetObjectResponse Response = Client.GetObject(UE::FS3GetObjectRequest
	{
		.BucketName = Args.Bucket,
		.Key = EncodeS3ObjectKeyForUrl(ManifestKey)
	});
	if (Args.bAllowMissing && Response.IsMissingObject())
	{
		// Persist confirmed absence; a missing local file must never imply an initial publication.
		const uint8 MissingManifest[] = { 'n', 'u', 'l', 'l', '\n' };
		if (!ASDCore::WriteBufferToFileAtomically(MissingManifest, Args.OutputFile))
		{
			UE_LOGF(LogASDTool, Error, "downloadmanifest: could not write missing-manifest result to '%ls'", *Args.OutputFile);
			return 1;
		}
		UE_LOGF(LogASDTool, Display, "downloadmanifest: no manifest at 's3://%ls/%ls'; recorded initial publication in '%ls'",
			*Args.Bucket, *ManifestKey, *Args.OutputFile);
		return 0;
	}
	if (!Response.IsOk())
	{
		TStringBuilder<512> ReadError;
		Response.GetErrorResponse(ReadError);
		UE_LOGF(LogASDTool, Error, "downloadmanifest: failed to read 's3://%ls/%ls': %ls", *Args.Bucket, *ManifestKey, ReadError.ToString());
		return 1;
	}

	const FSharedBuffer Body = Response.GetBody();
	if (Body.GetSize() == 0 || Body.GetSize() > uint64(MAX_int32))
	{
		UE_LOGF(LogASDTool, Error, "downloadmanifest: 's3://%ls/%ls' has an invalid size (%llu bytes)",
			*Args.Bucket, *ManifestKey, Body.GetSize());
		return 1;
	}
	const TArray<uint8> ManifestData(static_cast<const uint8*>(Body.GetData()), static_cast<int32>(Body.GetSize()));

	FString Error;
	ASDCore::FASDPSDBManifest Manifest;
	if (!ASDCore::ParseASDPSDBManifest(ManifestData, Manifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "downloadmanifest: manifest validation failed: %ls", *Error);
		return 1;
	}

	UE_LOGF(LogASDTool, Display,
		"downloadmanifest: fetched manifest for app '%ls' / engine '%ls' / build '%ls' with %d artifact(s)",
		*Manifest.Identity.AppName, *Manifest.Identity.EngineName, *Manifest.SourceBuild, Manifest.Files.Num());

	if (!ASDCore::WriteBufferToFileAtomically(ManifestData, Args.OutputFile))
	{
		UE_LOGF(LogASDTool, Error, "downloadmanifest: could not write '%ls'", *Args.OutputFile);
		return 1;
	}
	UE_LOGF(LogASDTool, Display, "downloadmanifest: manifest written to '%ls'", *Args.OutputFile);
	return 0;
}

// ================================================================================================
// setupcompilejobs -- discover plugins + adapters, build a job list, write it as JSON to disk.
//
// Useful as a pipeline debugging step: inspect what jobs the pipeline would create before
// running them. JSON output is compatible with compilepsdbs and compilepso.
//
// Also writes publish_plan.json next to compile_jobs.json: the publish action decided against
// -ExistingManifest, which uploadpsdbs consumes.
//
// Usage: ASDTool setupcompilejobs -SODBPath=<file_or_dir> -OutputDir=<dir>
//          (-PluginDir=<store_dir> | -PreviewPlugin=<dir>[;<dir>...])
//          (each preview dir holds D3D12StateObjectCompilerPlugin.json and is compiled instead of
//           the store; -PluginDir is ignored when -PreviewPlugin is given)
//          [-AdapterFamily=<name>] [-ABI=<uint64>]
//          [-CompileProfileFile=<path>] [-Profile=<name>] [-LocalAdapter]
//          [-ExistingManifest=<path>] [-RequireSameSODB] [-AllowCoverageLoss]
//          [-PSDBDelivery=File|BPT]  (default: the baseline's delivery, else File; must match a same-SODB baseline, a new SODB may switch)
//          [-PerLibrary [-ExistingManifestDir=<dir>] [-LibraryAssignment=<ShaderLibraryAssignment json, version 2>]]
//
// -LibraryAssignment: the assignment compilepsdbs exports the install-on-demand libraries with. Their shader groups
// and the export's settings go into their CompileInputsId, so a baseline is current only for the same ones.
//
// -PerLibrary: every SODB in -SODBPath is a library with its own PSDB and manifest, in the published
// layout: default.sodb (the default group, if it has shaders) publishes the default manifest at the
// root, every other library in <library>/. Each library is planned against its baseline in that layout
// under -ExistingManifestDir and writes its outputs and publish_plan.json in its folder under
// -OutputDir. Without baselines every library is Initial. With baselines and -RequireSameSODB the
// libraries must match them exactly. All libraries publish with one delivery, so every library must
// resolve the same one. compile_jobs.json holds every library's jobs and lists every library with its
// publish dir (empty for the default group); compilepsdbs then compiles per library, and uploadpsdbs
// runs once per listed library.
// ================================================================================================
static bool WritePublishPlanToOutputDir(const FString& OutputDir, const FASDPublishPlan& Plan, const TCHAR* CommandLabel)
{
	const FString PlanPath = FPaths::Combine(OutputDir, ASDPublishPlanFileName);
	FString WriteError;
	if (!WriteASDPublishPlan(PlanPath, Plan, WriteError))
	{
		UE_LOGF(LogASDTool, Error, "%ls: %ls", CommandLabel, *WriteError);
		return false;
	}
	UE_LOGF(LogASDTool, Display, "%ls: wrote publish plan (%ls, %d group(s)) to %ls",
		CommandLabel, PublishActionToString(Plan.Action), Plan.Groups.Num(), *PlanPath);
	return true;
}

/** Builds the job list and writes the publish plans: one in OutputDir, or one per library folder. */
static bool BuildJobListAndWritePlans(const FBuildCompileJobListParams& Setup, ASDCore::FASDCompileJobList& OutJobList, const TCHAR* CommandLabel)
{
	FString BuildError;
	if (!Setup.bPerLibrary)
	{
		FASDPublishPlan Plan;
		if (!BuildCompileJobList(Setup, OutJobList, Plan, BuildError))
		{
			UE_LOGF(LogASDTool, Error, "%ls: %ls", CommandLabel, *BuildError);
			return false;
		}
		return WritePublishPlanToOutputDir(Setup.OutputDir, Plan, CommandLabel);
	}

	TArray<FLibraryPublishPlan> LibraryPlans;
	if (!BuildPerLibraryCompileJobList(Setup, OutJobList, LibraryPlans, BuildError))
	{
		UE_LOGF(LogASDTool, Error, "%ls: %ls", CommandLabel, *BuildError);
		return false;
	}
	for (const FLibraryPublishPlan& LibraryPlan : LibraryPlans)
	{
		if (!WritePublishPlanToOutputDir(LibraryPlan.OutputDir, LibraryPlan.Plan, CommandLabel))
		{
			return false;
		}
	}
	return true;
}

int32 SetupCompileJobs(const ASDCore::FApplicationDesc& AppDesc)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FBuildCompileJobListParams Setup;
	if (!ParseBuildJobListParams(CmdLine, Setup, AppDesc, TEXT("setupcompilejobs")))
	{
		return 1;
	}

	ASDCore::FASDCompileJobList JobList;
	if (!BuildJobListAndWritePlans(Setup, JobList, TEXT("setupcompilejobs")))
	{
		return 1;
	}

	// Write the job list to a JSON file alongside the output directory for debugging/inspection.
	const FString JsonPath = FPaths::Combine(Setup.OutputDir, TEXT("compile_jobs.json"));
	FString WriteError;
	if (!ASDCore::WriteASDCompileJobList(JsonPath, JobList, WriteError))
	{
		UE_LOGF(LogASDTool, Error, "setupcompilejobs: failed to write job list: %ls", *WriteError);
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "setupcompilejobs: wrote %d job(s) to %ls", JobList.Jobs.Num(), *JsonPath);
	return 0;
}

// ================================================================================================
// compilepsdbs -- build a job list or read one from JSON, then run the pipeline.
//
// Two modes:
//   1. With -JobListFile=<path>: read a pre-built job list JSON (produced by setupcompilejobs).
//      Handy for replaying a specific job list without re-running discovery.
//   2. Without -JobListFile: build the job list from discovery args (the standard flow).
//
// Usage (build mode): ASDTool compilepsdbs -SODBPath=<file_or_dir> -OutputDir=<dir>
//          (-PluginDir=<store_dir> | -PreviewPlugin=<dir>[;<dir>...])  (see setupcompilejobs)
//          [-AdapterFamily=<name>] [-ABI=<uint64>]
//          [-CompileProfileFile=<path>] [-Profile=<name>] [-LocalAdapter]
//          [-ExistingManifest=<path>] [-RequireSameSODB] [-AllowCoverageLoss] (job-list input)
//          [-PSDBDelivery=File|BPT] (job-list input)
//          [-PerLibrary [-ExistingManifestDir=<dir>]] (see setupcompilejobs)
//          [-DDCCache] [-DDCFetchOnly] [-CompressChunkSize=<MB>] [-CompressLevel=Normal|Optimal2] [-NoCompress]
//          (also writes publish_plan.json to -OutputDir)
//          -DDCFetchOnly implies -DDCCache: cached PSOs are fetched, nothing is put.
// Usage (JSON mode): ASDTool compilepsdbs -JobListFile=<path> [-PSDBDelivery=File|BPT] (must match the job list)
// Shared: [-CompileBackend=InProcess|Exe] [-Sequential] [-SerialMergeAndCompression]
//         [-ParallelDiskWrite] [-NoCompress] [-UBA] [-UBABatchSize=<n>]
//         [-GroupPSDBValues] (orders PSDB rows by object code for better compression)
//         [-ManifestPath=<path>] [-SourceBuild=<id>] [-KeepReports]
//         A per-library job list (setupcompilejobs -PerLibrary) needs that run's -OutputDir and no
//          -ManifestPath: the default group publishes <OutputDir>/manifest.json, every other library
//          <OutputDir>/<library>/manifest.json.
//         Published groups' report folders are deleted (-KeepReports keeps the reports); failed or
//         withheld groups keep theirs. Empty Temp/ folders are removed. A failed publish keeps every
//         report folder.
//         [-LibraryAssignment=<ShaderLibraryAssignment json, version 2>] (per-library job lists): also
//          publishes each install-on-demand library job as an install-on-demand container with one blob
//          per shader group, in place of its PSDB file (manifest kind ondemand).
// ================================================================================================
int32 CompilePSDBs(const ASDCore::FApplicationDesc& AppDesc)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CompilePSDBs_Command);
	const TCHAR* CmdLine = FCommandLine::Get();

	// Resolve the job list: either read from JSON or build from discovery args.
	ASDCore::FASDCompileJobList JobList;

	FString JobListFile;
	FParse::Value(CmdLine, TEXT("-JobListFile="), JobListFile);

	if (!JobListFile.IsEmpty())
	{
		// Mode 1: read pre-built job list from JSON.
		FString LoadError;
		if (!ASDCore::ReadASDCompileJobList(JobListFile, JobList, LoadError))
		{
			UE_LOGF(LogASDTool, Error, "compilepsdbs: %ls", *LoadError);
			return 1;
		}
		ASDCore::EPSDBDelivery RequestedDelivery = JobList.Delivery;
		bool bDeliveryGiven = false;
		if (!ParseDeliveryArg(CmdLine, TEXT("compilepsdbs"), RequestedDelivery, bDeliveryGiven))
		{
			return 1;
		}
		if (bDeliveryGiven && RequestedDelivery != JobList.Delivery)
		{
			UE_LOGF(LogASDTool, Error, "compilepsdbs: -PSDBDelivery=%ls conflicts with the job list (%ls); rerun setupcompilejobs.",
				ASDCore::GetPSDBDeliveryName(RequestedDelivery), ASDCore::GetPSDBDeliveryName(JobList.Delivery));
			return 1;
		}
		UE_LOGF(LogASDTool, Display, "compilepsdbs: loaded %d job(s) from %ls", JobList.Jobs.Num(), *JobListFile);
	}
	else
	{
		// Mode 2: build the job list from discovery args (the standard pipeline flow).
		FBuildCompileJobListParams Setup;
		if (!ParseBuildJobListParams(CmdLine, Setup, AppDesc, TEXT("compilepsdbs")))
		{
			return 1;
		}

		if (!BuildJobListAndWritePlans(Setup, JobList, TEXT("compilepsdbs")))
		{
			return 1;
		}
	}

	FCompilePSDBPipelineConfig Config;

	// Compile-time config knobs are CLI-owned; delivery comes from the job list.
	Config.bCompress = !FParse::Param(CmdLine, TEXT("NoCompress"));
	Config.bGroupPSDBValues = FParse::Param(CmdLine, TEXT("GroupPSDBValues"));
	if (FParse::Param(CmdLine, TEXT("CompressLegacy")))
	{
		Config.CompressRecipe = ASDCore::ECompressRecipe::Optimal2Parallel;
	}
	FString CompressLevel;
	if (FParse::Value(CmdLine, TEXT("-CompressLevel="), CompressLevel))
	{
		if (CompressLevel.Equals(TEXT("Normal"), ESearchCase::IgnoreCase))
		{
			Config.CompressRecipe = ASDCore::ECompressRecipe::NormalSingleThreaded;
		}
		else if (CompressLevel.Equals(TEXT("Optimal2"), ESearchCase::IgnoreCase))
		{
			Config.CompressRecipe = ASDCore::ECompressRecipe::Optimal2Parallel;
		}
		else
		{
			UE_LOGF(LogASDTool, Error, "Unknown -CompressLevel=%ls. Expected Normal or Optimal2.", *CompressLevel);
			return 1;
		}
	}
	Config.bSequential = FParse::Param(CmdLine, TEXT("Sequential"));
	Config.bSerialMergeAndCompression = FParse::Param(CmdLine, TEXT("SerialMergeAndCompression"));
	Config.bParallelDiskWrite = FParse::Param(CmdLine, TEXT("ParallelDiskWrite"));
	Config.bUBAShardsInMemory = !FParse::Param(CmdLine, TEXT("NoUBAShardsInMemory"));

	FString ChunkSizeStr;
	if (FParse::Value(CmdLine, TEXT("-CompressChunkSize="), ChunkSizeStr))
	{
		Config.CompressChunkSizeMB = FCString::Atoi(*ChunkSizeStr);
	}
	Config.bDDCFetchOnly = FParse::Param(CmdLine, TEXT("DDCFetchOnly"));
	Config.bUseDDCCache = Config.bDDCFetchOnly || FParse::Param(CmdLine, TEXT("DDCCache"));
	// Delivery is defined when the job list is created.
	Config.Delivery = JobList.Delivery;
	Config.bKeepReports = FParse::Param(CmdLine, TEXT("KeepReports"));
	// An empty -ManifestPath= counts as absent: it would fall back to the derived path below.
	const bool bHasManifestPathArg = FParse::Value(CmdLine, TEXT("-ManifestPath="), Config.ManifestPath)
		&& !Config.ManifestPath.IsEmpty();
	FParse::Value(CmdLine, TEXT("-OutputDir="), Config.OutputDir);
	FParse::Value(CmdLine, TEXT("-SourceBuild="), Config.SourceBuild);
	// The job list decides the mode: setupcompilejobs -PerLibrary lists the libraries.
	Config.bPerLibrary = !JobList.Libraries.IsEmpty();
	FString ArgError;
	if (Config.bPerLibrary && (bHasManifestPathArg || Config.OutputDir.IsEmpty()))
	{
		UE_LOGF(LogASDTool, Error, "compilepsdbs: a per-library job list needs -OutputDir= (the setup output root) and takes no -ManifestPath=");
		return 1;
	}
	// Per library there is one manifest per library under -OutputDir, so the single -ManifestPath check does not apply
	if (!Config.bPerLibrary && !ValidateBptManifestPathArg(Config.Delivery == ASDCore::EPSDBDelivery::Bpt, bHasManifestPathArg, ArgError))
	{
		UE_LOGF(LogASDTool, Error, "compilepsdbs: %ls", *ArgError);
		return 1;
	}
	if (!Config.bPerLibrary)
	{
		if (Config.ManifestPath.IsEmpty() && !JobList.Jobs.IsEmpty())
		{
			Config.ManifestPath = FPaths::GetPath(FPaths::GetPath(FPaths::GetPath(JobList.Jobs[0].OutputPath))) / TEXT("manifest.json");
		}
		if (Config.OutputDir.IsEmpty() && !Config.ManifestPath.IsEmpty())
		{
			Config.OutputDir = FPaths::GetPath(Config.ManifestPath);
		}
		// A job list with 0 jobs cannot derive the manifest path from a job output; fall back to OutputDir.
		if (Config.ManifestPath.IsEmpty() && !Config.OutputDir.IsEmpty())
		{
			Config.ManifestPath = Config.OutputDir / TEXT("manifest.json");
		}
	}
	if (Config.SourceBuild.IsEmpty())
	{
		Config.SourceBuild = LexToString(JobList.AppDesc.AppVersion);
	}

	// Install-on-demand export: the libraries' shader groups come from the build's library assignment (version 2)
	FString LibraryAssignmentPath;
	if (FParse::Value(CmdLine, TEXT("-LibraryAssignment="), LibraryAssignmentPath, /*bShouldStopOnSeparator*/ false) && !LibraryAssignmentPath.IsEmpty())
	{
		if (!Config.bPerLibrary)
		{
			UE_LOGF(LogASDTool, Error, "compilepsdbs: -LibraryAssignment= needs a per-library job list (setupcompilejobs -PerLibrary)");
			return 1;
		}
		if (!LoadOnDemandLibraries(LibraryAssignmentPath, TEXT("compilepsdbs"), Config.OnDemandLibraries))
		{
			return 1;
		}
	}
	// The libraries' CompileInputsIds hold the assignment setupcompilejobs planned with; exporting with another would
	// publish containers those ids and the baseline decisions do not describe
	for (const ASDCore::FASDCompileJobLibrary& Library : JobList.Libraries)
	{
		const ShaderIndex::FLibraryAssignment* OnDemandLibrary = Config.OnDemandLibraries.Find(Library.Name);
		const FIoHash OnDemandInputsId = OnDemandLibrary ? OnDemandExport::ComputeOnDemandInputsId(*OnDemandLibrary) : FIoHash::Zero;
		if (OnDemandInputsId != Library.OnDemandInputsId)
		{
			UE_LOGF(LogASDTool, Error, "compilepsdbs: library '%ls': the install-on-demand inputs of -LibraryAssignment= (%ls) are not those setupcompilejobs planned with (%ls); pass the same assignment to both",
				*Library.Name, *LexToString(OnDemandInputsId), *LexToString(Library.OnDemandInputsId));
			return 1;
		}
	}

	// Dispatch mode: where the workers run (-UBA = other machines, else this machine).
	Config.DispatchMode = FParse::Param(CmdLine, TEXT("UBA")) ? EDispatchMode::UBA : EDispatchMode::Local;
	if (Config.DispatchMode == EDispatchMode::UBA)
	{
		FParse::Value(CmdLine, TEXT("-UBABatchSize="), Config.UbaBatchSize);
	}

	// Local compiler selection. UBA requires the in-process worker.
	FString BackendStr;
	if (FParse::Value(CmdLine, TEXT("-CompileBackend="), BackendStr))
	{
		if (!ParseCompileBackend(BackendStr, Config.CompileBackend))
		{
			UE_LOGF(LogASDTool, Error, "compilepsdbs: unknown -CompileBackend '%ls' (expected InProcess or Exe)", *BackendStr);
			return 1;
		}
	}

	const int32 Result = RunCompilePSDBPipeline(JobList, Config);
	return (Result == 0) ? 0 : 1;
}

// ================================================================================================
// uploadpsdbs -- upload the compiled PSDB set and its manifest to S3.
//
// Usage: ASDTool uploadpsdbs -InputDir=<dir> -Bucket=<bucket> -UploadPath=<prefix>
//          -Region=<region> -CredentialsFile=<file> -CredentialsProfile=<name>
//          [-PublishPlan=<file>]          default: <InputDir>/publish_plan.json
//          [-ExistingManifest=<baseline-file>]   required for Update/Replace plans
//          [-MaxConcurrentUploads=<n>]   default: 16
// ================================================================================================

static void PrintUploadUsage()
{
	UE_LOGF(LogASDTool, Display, "uploadpsdbs: upload manifest.json and PSDB files to S3");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Required:");
	UE_LOGF(LogASDTool, Display, "    -InputDir=<directory>       Directory containing manifest.json and PSDB files");
	UE_LOGF(LogASDTool, Display, "    -Bucket=<bucket>            S3 bucket name");
	UE_LOGF(LogASDTool, Display, "    -UploadPath=<prefix>        S3 object prefix");
	UE_LOGF(LogASDTool, Display, "    -Region=<region>            AWS region");
	UE_LOGF(LogASDTool, Display, "    -CredentialsFile=<file>     AWS credentials file");
	UE_LOGF(LogASDTool, Display, "    -CredentialsProfile=<name>  AWS credentials profile");
	UE_LOGF(LogASDTool, Display, "");
	UE_LOGF(LogASDTool, Display, "Optional:");
	UE_LOGF(LogASDTool, Display, "    -PublishPlan=<file>          Setup's publish plan (default: <InputDir>/publish_plan.json)");
	UE_LOGF(LogASDTool, Display, "    -ExistingManifest=<file>     Local baseline manifest; required for Update and Replace plans");
	UE_LOGF(LogASDTool, Display, "    -MaxConcurrentUploads=<n>    Simultaneous uploads (default: %d)", DefaultMaxConcurrentUploads);
}

static bool ParseUploadConfig(FPSDBUploadConfig& OutConfig)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-InputDir="),             OutConfig.InputDir);
	FParse::Value(CmdLine, TEXT("-Bucket="),               OutConfig.Bucket);
	FParse::Value(CmdLine, TEXT("-UploadPath="),           OutConfig.UploadPath);
	FParse::Value(CmdLine, TEXT("-Region="),               OutConfig.Region);
	FParse::Value(CmdLine, TEXT("-CredentialsFile="),      OutConfig.CredentialsFile);
	FParse::Value(CmdLine, TEXT("-CredentialsProfile="),   OutConfig.CredentialsProfile);
	FParse::Value(CmdLine, TEXT("-ExistingManifest="),     OutConfig.ExistingManifest);
	FParse::Value(CmdLine, TEXT("-PublishPlan="),          OutConfig.PublishPlanPath);
	FParse::Value(CmdLine, TEXT("-MaxConcurrentUploads="), OutConfig.MaxConcurrentUploads);
	if (FParse::Param(CmdLine, TEXT("Update")))
	{
		UE_LOGF(LogASDTool, Warning, "uploadpsdbs: -Update is ignored; the publish action comes from the publish plan");
	}

	auto MissingArg = [](const TCHAR* Name) -> bool
	{
		PrintUploadUsage();
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: %ls is required", Name);
		return false;
	};

	if (OutConfig.InputDir.IsEmpty())
	{
		return MissingArg(TEXT("-InputDir"));
	}
	if (OutConfig.Bucket.IsEmpty())
	{
		return MissingArg(TEXT("-Bucket"));
	}
	if (OutConfig.UploadPath.IsEmpty())
	{
		return MissingArg(TEXT("-UploadPath"));
	}
	if (OutConfig.Region.IsEmpty())
	{
		return MissingArg(TEXT("-Region"));
	}
	if (OutConfig.CredentialsFile.IsEmpty())
	{
		return MissingArg(TEXT("-CredentialsFile"));
	}
	if (OutConfig.CredentialsProfile.IsEmpty())
	{
		return MissingArg(TEXT("-CredentialsProfile"));
	}
	// Normalize so relative paths can be derived by prefix removal, and so the prefix never
	// contributes an empty key segment.
	FPaths::NormalizeDirectoryName(OutConfig.InputDir);
	if (!OutConfig.ExistingManifest.IsEmpty())
	{
		OutConfig.ExistingManifest = FPaths::ConvertRelativePathToFull(OutConfig.ExistingManifest);
	}
	if (OutConfig.PublishPlanPath.IsEmpty())
	{
		OutConfig.PublishPlanPath = OutConfig.InputDir / ASDPublishPlanFileName;
	}
	OutConfig.UploadPath.RemoveFromStart(TEXT("/"));
	OutConfig.UploadPath.RemoveFromEnd(TEXT("/"));

	if (OutConfig.UploadPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: -UploadPath must name a prefix, not the bucket root");
		return false;
	}

	OutConfig.MaxConcurrentUploads = FMath::Clamp(OutConfig.MaxConcurrentUploads, 1, 64);

	return true;
}

int32 UploadPSDBs()
{
	FPSDBUploadConfig Config;
	if (!ParseUploadConfig(Config))
	{
		return 1;
	}
	return RunPSDBUpload(Config);
}

} // namespace ASDTool
