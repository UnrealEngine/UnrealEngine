// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ASDToolCommands.h"

#include "ASDPSDBManifest.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "S3/S3Client.h"
#include "Setup/ASDPublishPlan.h"
#include "Ssl.h"

namespace ASDTool
{

// ================================================================================================
// uploadpsdbs -- upload the compiled PSDB set and its manifest to S3.
//
// Uses the shared S3Client module (SigV4 over cURL) rather than shelling out to the AWS CLI, so
// the S3 details stay inside the tool instead of the build graph.
//
// Usage: ASDTool uploadpsdbs -InputDir=<dir> -Bucket=<bucket> -UploadPath=<prefix>
//          -Region=<region> -CredentialsFile=<file> -CredentialsProfile=<name>
//          [-PublishPlan=<file>]          default: <InputDir>/publish_plan.json
//          [-ExistingManifest=<baseline-file>]   required for Update/Replace plans
//          [-MaxConcurrentUploads=<n>]   default: 16
// ================================================================================================

// S3 rejects a single PUT above 5 GiB and this tool does not implement multipart upload, but the
// stored artifact is buffered in a 32-bit TArray first, so MAX_int32 is the binding limit. PSDBs
// are far smaller than this, so exceeding it means something upstream went wrong. Raising the cap
// requires a 64-bit upload buffer and the matching S3 client work; both are out of scope here.
static constexpr uint64 MaxSingleUploadSize = uint64(MAX_int32);

// Matches the IAS uploader's default concurrency (FUploadSettings::MaxConcurrentUploads).
static constexpr int32 DefaultMaxConcurrentUploads = 16;

//--------------------------------------------------------------------------------------------------
// Command-line arguments
//--------------------------------------------------------------------------------------------------

struct FUploadPSDBsArgs
{
	FString InputDir;
	FString Bucket;
	FString UploadPath;
	FString Region;
	FString CredentialsFile;
	FString CredentialsProfile;
	FString ExistingManifest;
	FString PublishPlanPath;
	int32   MaxConcurrentUploads = DefaultMaxConcurrentUploads;
};

// One file to upload: where it is on disk, and the S3 object key it lands under.
struct FUploadItem
{
	FString LocalPath;
	FString ObjectKey;
};

// Payloads are final-manifest entries absent from the baseline; the final manifest is published last.
struct FUploadPlan
{
	TArray<FUploadItem> PSDBs;
	FUploadItem         Manifest;
	bool                bNothingToPublish = false;  // NoOp plan
	bool                bHasBaseline = false;       // Publish conditionally on the verified baseline ETag
};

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

static bool ParseArgs(FUploadPSDBsArgs& OutArgs)
{
	const TCHAR* CmdLine = FCommandLine::Get();

	FParse::Value(CmdLine, TEXT("-InputDir="),             OutArgs.InputDir);
	FParse::Value(CmdLine, TEXT("-Bucket="),               OutArgs.Bucket);
	FParse::Value(CmdLine, TEXT("-UploadPath="),           OutArgs.UploadPath);
	FParse::Value(CmdLine, TEXT("-Region="),               OutArgs.Region);
	FParse::Value(CmdLine, TEXT("-CredentialsFile="),      OutArgs.CredentialsFile);
	FParse::Value(CmdLine, TEXT("-CredentialsProfile="),   OutArgs.CredentialsProfile);
	FParse::Value(CmdLine, TEXT("-ExistingManifest="),     OutArgs.ExistingManifest);
	FParse::Value(CmdLine, TEXT("-PublishPlan="),          OutArgs.PublishPlanPath);
	FParse::Value(CmdLine, TEXT("-MaxConcurrentUploads="), OutArgs.MaxConcurrentUploads);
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

	if (OutArgs.InputDir.IsEmpty())
	{
		return MissingArg(TEXT("-InputDir"));
	}
	if (OutArgs.Bucket.IsEmpty())
	{
		return MissingArg(TEXT("-Bucket"));
	}
	if (OutArgs.UploadPath.IsEmpty())
	{
		return MissingArg(TEXT("-UploadPath"));
	}
	if (OutArgs.Region.IsEmpty())
	{
		return MissingArg(TEXT("-Region"));
	}
	if (OutArgs.CredentialsFile.IsEmpty())
	{
		return MissingArg(TEXT("-CredentialsFile"));
	}
	if (OutArgs.CredentialsProfile.IsEmpty())
	{
		return MissingArg(TEXT("-CredentialsProfile"));
	}
	// Normalize so relative paths can be derived by prefix removal, and so the prefix never
	// contributes an empty key segment.
	FPaths::NormalizeDirectoryName(OutArgs.InputDir);
	if (!OutArgs.ExistingManifest.IsEmpty())
	{
		OutArgs.ExistingManifest = FPaths::ConvertRelativePathToFull(OutArgs.ExistingManifest);
	}
	if (OutArgs.PublishPlanPath.IsEmpty())
	{
		OutArgs.PublishPlanPath = OutArgs.InputDir / ASDPublishPlanFileName;
	}
	OutArgs.UploadPath.RemoveFromStart(TEXT("/"));
	OutArgs.UploadPath.RemoveFromEnd(TEXT("/"));

	if (OutArgs.UploadPath.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: -UploadPath must name a prefix, not the bucket root");
		return false;
	}

	OutArgs.MaxConcurrentUploads = FMath::Clamp(OutArgs.MaxConcurrentUploads, 1, 64);

	return true;
}

//--------------------------------------------------------------------------------------------------
// Upload planning: publish only manifest-listed artifacts, never unlisted outputs or compile scratch.
//--------------------------------------------------------------------------------------------------

static bool MakeUploadItem(const FUploadPSDBsArgs& Args, const FString& FilePath, FUploadItem& OutItem)
{
	const int64 FileSize = IFileManager::Get().FileSize(*FilePath);
	if (FileSize < 0)
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: cannot determine size of '%ls'", *FilePath);
		return false;
	}

	if (uint64(FileSize) > MaxSingleUploadSize)
	{
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: '%ls' is %lld bytes, above the %llu byte limit for a single upload; multipart upload is not supported",
			*FilePath, FileSize, MaxSingleUploadSize);
		return false;
	}

	FString RelativePath = FilePath;
	if (!RelativePath.RemoveFromStart(Args.InputDir))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: file is outside input directory: %ls", *FilePath);
		return false;
	}

	RelativePath.ReplaceInline(TEXT("\\"), TEXT("/"));
	RelativePath.RemoveFromStart(TEXT("/"));

	OutItem.LocalPath = FilePath;
	OutItem.ObjectKey = Args.UploadPath / RelativePath;
	return true;
}

static bool LoadManifestFile(
	const FString& FilePath,
	TArray<uint8>& OutData,
	ASDCore::FASDPSDBManifest& OutManifest)
{
	FString Error;
	if (!FFileHelper::LoadFileToArray(OutData, *FilePath))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: could not read manifest '%ls'", *FilePath);
		return false;
	}
	if (!ASDCore::ParseASDPSDBManifest(OutData, OutManifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: invalid manifest '%ls': %ls", *FilePath, *Error);
		return false;
	}
	return true;
}

// ArtifactId covers the stored bytes, including compression when enabled.
static bool VerifyArtifactIdentity(const FUploadItem& Item, const ASDCore::FASDPSDBManifestEntry& Entry)
{
	FIoHash ArtifactId;
	int64 ArtifactSize = 0;
	if (!ASDCore::HashFileContents(Item.LocalPath, ArtifactId, ArtifactSize))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: could not hash '%ls'", *Item.LocalPath);
		return false;
	}
	if (ArtifactSize != Entry.ArtifactSize || ArtifactId != Entry.ArtifactId)
	{
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: '%ls' does not match its manifest entry (size %lld, expected %lld; artifactId %ls, expected %ls)",
			*Item.LocalPath, ArtifactSize, Entry.ArtifactSize, *LexToString(ArtifactId), *LexToString(Entry.ArtifactId));
		return false;
	}
	return true;
}

// Missing outputs withhold a group; duplicate or unplanned outputs fail the publish.
static bool SelectCompleteGroups(
	const FASDPublishPlan& PublishPlan,
	const ASDCore::FASDPSDBManifest& Delta,
	ASDCore::FASDPSDBManifest& OutCompleteDelta,
	TSet<ASDCore::FASDPSDBGroupKey>& OutCompleteGroups)
{
	TMap<ASDCore::FASDPSDBGroupKey, const FASDPublishPlanGroup*> PlanGroups;
	for (const FASDPublishPlanGroup& Group : PublishPlan.Groups)
	{
		PlanGroups.Add(ASDCore::FASDPSDBGroupKey(Group.AdapterFamily, Group.ABI), &Group);
	}

	TMap<ASDCore::FASDPSDBGroupKey, TSet<FString>> OutputsByGroup;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Delta.Files)
	{
		const ASDCore::FASDPSDBGroupKey GroupKey(Entry.AdapterFamily, Entry.ABI);
		const FASDPublishPlanGroup* const* Group = PlanGroups.Find(GroupKey);
		if (!Group)
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: delta entry '%ls' (%ls / %llu) is not in the publish plan",
				*Entry.Path, *Entry.AdapterFamily, Entry.ABI);
			return false;
		}
		const FString Name = FPaths::GetCleanFilename(Entry.Path);
		if (!(*Group)->ExpectedOutputs.Contains(Name) || Entry.CompileInputsId != (*Group)->CompileInputsId
			|| !Entry.CompilerVersion.Equals((*Group)->CompilerVersion, ESearchCase::CaseSensitive))
		{
			UE_LOGF(LogASDTool, Error,
				"uploadpsdbs: delta entry '%ls' does not match its planned group (expected outputs, compilerVersion, or compileInputsId %ls)",
				*Entry.Path, *LexToString((*Group)->CompileInputsId));
			return false;
		}
		bool bDuplicate = false;
		OutputsByGroup.FindOrAdd(GroupKey).Add(Name, &bDuplicate);
		if (bDuplicate)
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: duplicate output '%ls' in group %ls / %llu", *Name, *Entry.AdapterFamily, Entry.ABI);
			return false;
		}
	}

	OutCompleteGroups.Reset();
	for (const FASDPublishPlanGroup& Group : PublishPlan.Groups)
	{
		const ASDCore::FASDPSDBGroupKey GroupKey(Group.AdapterFamily, Group.ABI);
		const TSet<FString>* Outputs = OutputsByGroup.Find(GroupKey);
		const int32 NumOutputs = Outputs ? Outputs->Num() : 0;
		if (NumOutputs != Group.ExpectedOutputs.Num())
		{
			UE_LOGF(LogASDTool, Warning, "uploadpsdbs: group %ls / %llu is incomplete (%d of %d outputs); not publishing it",
				*Group.AdapterFamily, Group.ABI, NumOutputs, Group.ExpectedOutputs.Num());
			continue;
		}
		OutCompleteGroups.Add(GroupKey);
	}

	OutCompleteDelta = Delta;
	OutCompleteDelta.Files.Reset();
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Delta.Files)
	{
		if (OutCompleteGroups.Contains(ASDCore::FASDPSDBGroupKey(Entry.AdapterFamily, Entry.ABI)))
		{
			OutCompleteDelta.Files.Add(Entry);
		}
	}
	return true;
}

// The publish plan decides the action. The final manifest is built from the complete groups and
// written beside the delta; only final entries absent from the baseline are uploaded.
static bool BuildUploadPlan(const FUploadPSDBsArgs& Args, FUploadPlan& OutPlan, TArray<uint8>& OutBaselineData)
{
	const FString ManifestPath = Args.InputDir / TEXT("manifest.json");
	ASDCore::FASDPSDBManifest Delta;
	TArray<uint8> DeltaData;
	if (!LoadManifestFile(ManifestPath, DeltaData, Delta))
	{
		return false;
	}

	FASDPublishPlan PublishPlan;
	FString Error;
	if (!ReadASDPublishPlan(Args.PublishPlanPath, PublishPlan, Error))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: cannot read publish plan '%ls': %ls", *Args.PublishPlanPath, *Error);
		return false;
	}
	UE_LOGF(LogASDTool, Display, "uploadpsdbs: publish action %ls, %d planned group(s)",
		PublishActionToString(PublishPlan.Action), PublishPlan.Groups.Num());

	const bool bNeedsBaseline = PublishPlan.Action == EASDPublishAction::Update || PublishPlan.Action == EASDPublishAction::Replace;
	if (bNeedsBaseline && Args.ExistingManifest.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: a %ls plan requires -ExistingManifest", PublishActionToString(PublishPlan.Action));
		return false;
	}
	if (PublishPlan.Action == EASDPublishAction::Initial && !Args.ExistingManifest.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: -ExistingManifest is not valid for an Initial plan");
		return false;
	}
	if (!Delta.Files.IsEmpty() && Delta.SODBId != PublishPlan.SODBId)
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: delta SODB %ls does not match the publish plan SODB %ls",
			*LexToString(Delta.SODBId), *LexToString(PublishPlan.SODBId));
		return false;
	}
	if (PublishPlan.Action == EASDPublishAction::NoOp)
	{
		if (!Delta.Files.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: NoOp publish plan but the delta lists %d file(s)", Delta.Files.Num());
			return false;
		}
		OutPlan.bNothingToPublish = true;
		return true;
	}

	ASDCore::FASDPSDBManifest Baseline;
	if (bNeedsBaseline)
	{
		if (!LoadManifestFile(Args.ExistingManifest, OutBaselineData, Baseline))
		{
			return false;
		}
		// Binds this publish to the exact baseline setup planned against.
		if (FIoHash::HashBuffer(OutBaselineData.GetData(), OutBaselineData.Num()) != PublishPlan.BaselineDigest)
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: baseline '%ls' changed since setup; rerun from setup", *Args.ExistingManifest);
			return false;
		}
		OutPlan.bHasBaseline = true;
	}

	ASDCore::FASDPSDBManifest CompleteDelta;
	TSet<ASDCore::FASDPSDBGroupKey> CompleteGroups;
	if (!SelectCompleteGroups(PublishPlan, Delta, CompleteDelta, CompleteGroups))
	{
		return false;
	}
	if (CompleteGroups.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: no planned group is complete; nothing published");
		return false;
	}

	// Replace starts from the delta alone: the baseline was compiled against a different SODB.
	const ASDCore::FASDPSDBManifest* ApplyBaseline = PublishPlan.Action == EASDPublishAction::Update ? &Baseline : nullptr;
	ASDCore::FASDPSDBManifest FinalManifest;
	if (!ASDCore::ApplyASDPSDBManifestDelta(ApplyBaseline, CompleteDelta, CompleteGroups, FinalManifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: cannot build the final manifest: %ls", *Error);
		return false;
	}

	// Keep the final manifest beside the delta for inspection.
	OutPlan.Manifest.LocalPath = Args.InputDir / TEXT("manifest.merged.json");
	OutPlan.Manifest.ObjectKey = Args.UploadPath / TEXT("manifest.json");
	if (!ASDCore::WriteASDPSDBManifest(OutPlan.Manifest.LocalPath, FinalManifest, Error))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: failed to write final manifest: %ls", *Error);
		return false;
	}

	// Never infer "already remote" from a missing local file: every new final entry must be local.
	TSet<TTuple<FString, FIoHash>> BaselineArtifacts;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline.Files)
	{
		BaselineArtifacts.Add(MakeTuple(Entry.Path, Entry.ArtifactId));
	}
	for (const ASDCore::FASDPSDBManifestEntry& Entry : FinalManifest.Files)
	{
		if (BaselineArtifacts.Contains(MakeTuple(Entry.Path, Entry.ArtifactId)))
		{
			continue;
		}
		FUploadItem& Item = OutPlan.PSDBs.AddDefaulted_GetRef();
		if (!MakeUploadItem(Args, Args.InputDir / Entry.Path, Item) || !VerifyArtifactIdentity(Item, Entry))
		{
			return false;
		}
	}
	return true;
}

//--------------------------------------------------------------------------------------------------
// Upload
//--------------------------------------------------------------------------------------------------

static bool LoadCredentials(const FUploadPSDBsArgs& Args, UE::FS3ClientCredentials& OutCredentials)
{
	// FS3CredentialsProfileStore::FromFile ignores its error output and returns an empty store for
	// an unreadable file, so check the file separately to keep the two failures distinguishable.
	if (!IFileManager::Get().FileExists(*Args.CredentialsFile))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: credentials file does not exist: %ls", *Args.CredentialsFile);
		return false;
	}

	const UE::FS3CredentialsProfileStore CredentialsStore =
		UE::FS3CredentialsProfileStore::FromFile(Args.CredentialsFile);

	if (!CredentialsStore.TryGetCredentials(Args.CredentialsProfile, OutCredentials))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: credentials file '%ls' has no profile '%ls'",
			*Args.CredentialsFile, *Args.CredentialsProfile);
		return false;
	}

	return true;
}

static bool UploadItem(UE::FS3Client& Client, const FString& Bucket, const FUploadItem& Item)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Item.LocalPath))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: failed to read '%ls'", *Item.LocalPath);
		return false;
	}

	// ObjectData is a non-owning view onto Data, so Data has to outlive the request.
	const UE::FS3PutObjectResponse Response = Client.TryPutObject(UE::FS3PutObjectRequest
	{
		.BucketName = Bucket,
		.Key        = Item.ObjectKey,
		.ObjectData = FMemoryView(Data.GetData(), Data.Num()),
		.IfNoneMatch = TEXT("*")
	});

	if (!Response.IsOk())
	{
		// Existing payloads are immutable; identical bytes also reconcile an ambiguously successful PUT.
		const UE::FS3GetObjectResponse Current = Client.GetObject(UE::FS3GetObjectRequest
		{
			.BucketName = Bucket,
			.Key        = Item.ObjectKey
		});
		if (Current.IsOk() && MakeMemoryView(Data).EqualBytes(Current.GetBody().GetView()))
		{
			UE_LOGF(LogASDTool, Display, "uploadpsdbs: '%ls' already holds identical payload bytes; treating as uploaded", *Item.ObjectKey);
			return true;
		}

		TStringBuilder<512> ErrorMsg;
		Response.GetErrorResponse(ErrorMsg);
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: failed to upload '%ls' as 's3://%ls/%ls': %ls",
			*Item.LocalPath, *Bucket, *Item.ObjectKey, ErrorMsg.ToString());
		return false;
	}

	UE_LOGF(LogASDTool, Display, "uploadpsdbs: uploaded '%ls' as '%ls' (%llu bytes)",
		*Item.LocalPath, *Item.ObjectKey, uint64(Data.Num()));
	return true;
}

// Shares one client across a fixed set of workers, the same shape the IAS uploader uses.
static bool UploadItems(UE::FS3Client& Client, const FUploadPSDBsArgs& Args, const TArray<FUploadItem>& Items)
{
	const int32 NumWorkers = FMath::Min(Args.MaxConcurrentUploads, Items.Num());

	FThreadSafeCounter NextIndex;
	FThreadSafeCounter FailureCount;

	ParallelFor(NumWorkers, [&Client, &Args, &Items, &NextIndex, &FailureCount](int32)
	{
		for (int32 Index = NextIndex.Increment() - 1; Index < Items.Num(); Index = NextIndex.Increment() - 1)
		{
			if (FailureCount.GetValue() > 0)
			{
				return;
			}

			if (!UploadItem(Client, Args.Bucket, Items[Index]))
			{
				FailureCount.Increment();
				return;
			}
		}
	});

	return FailureCount.GetValue() == 0;
}

// Verify baseline bytes against the origin and return their ETag for the conditional manifest PUT.
static bool VerifyRemoteBaseline(
	UE::FS3Client& Client,
	const FUploadPSDBsArgs& Args,
	const FString& ManifestKey,
	const TArray<uint8>& LocalBaselineData,
	FString& OutETag)
{
	const UE::FS3GetObjectResponse Response = Client.GetObject(UE::FS3GetObjectRequest
	{
		.BucketName = Args.Bucket,
		.Key        = ManifestKey
	});
	if (!Response.IsOk())
	{
		TStringBuilder<512> ErrorMsg;
		Response.GetErrorResponse(ErrorMsg);
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: remote baseline manifest is missing or unreadable at 's3://%ls/%ls': %ls",
			*Args.Bucket, *ManifestKey, ErrorMsg.ToString());
		return false;
	}

	const FSharedBuffer RemoteData = Response.GetBody();
	if (!MakeMemoryView(LocalBaselineData).EqualBytes(RemoteData.GetView()))
	{
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: local baseline '%ls' is stale; it does not match 's3://%ls/%ls'. Re-fetch the manifest and rerun from setup.",
			*Args.ExistingManifest, *Args.Bucket, *ManifestKey);
		return false;
	}

	OutETag = Response.GetETag();
	if (OutETag.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: 's3://%ls/%ls' returned no ETag; cannot publish conditionally",
			*Args.Bucket, *ManifestKey);
		return false;
	}
	return true;
}

// Create only if absent, or replace only the verified baseline ETag.
// After an ambiguous PUT failure, matching origin bytes also establish success.
static bool PublishManifest(UE::FS3Client& Client, const FString& Bucket, const FUploadItem& Manifest, const FString& BaselineETag)
{
	TArray<uint8> Data;
	if (!FFileHelper::LoadFileToArray(Data, *Manifest.LocalPath))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: failed to read '%ls'", *Manifest.LocalPath);
		return false;
	}

	UE::FS3PutObjectRequest Request
	{
		.BucketName = Bucket,
		.Key        = Manifest.ObjectKey,
		.ObjectData = FMemoryView(Data.GetData(), Data.Num())
	};
	Request.IfMatch = BaselineETag;
	if (BaselineETag.IsEmpty())
	{
		Request.IfNoneMatch = TEXT("*");
	}

	const UE::FS3PutObjectResponse Response = Client.TryPutObject(Request);
	if (Response.IsOk())
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: published '%ls' as '%ls'", *Manifest.LocalPath, *Manifest.ObjectKey);
		return true;
	}

	const UE::FS3GetObjectResponse Current = Client.GetObject(UE::FS3GetObjectRequest
	{
		.BucketName = Bucket,
		.Key        = Manifest.ObjectKey
	});
	if (Current.IsOk() && MakeMemoryView(Data).EqualBytes(Current.GetBody().GetView()))
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: '%ls' already holds this manifest; treating as published", *Manifest.ObjectKey);
		return true;
	}

	TStringBuilder<512> ErrorMsg;
	Response.GetErrorResponse(ErrorMsg);
	UE_LOGF(LogASDTool, Error,
		"uploadpsdbs: failed to publish 's3://%ls/%ls': %ls. If another publisher changed the manifest, rerun from setup against the new manifest.",
		*Bucket, *Manifest.ObjectKey, ErrorMsg.ToString());
	return false;
}

int32 UploadPSDBs()
{
	// Load the SSL module here, on the game thread. FSslModule::Get() asserts IsInGameThread() only
	// while the module is still unloaded, because it lazily calls FModuleManager::LoadModuleChecked.
	// The uploads below run through ParallelFor, and S3Client's SSL context callback is the first
	// thing that would touch the module, so without this warm-up that load lands on a worker thread.
	FSslModule::Get();

	FUploadPSDBsArgs Args;
	if (!ParseArgs(Args))
	{
		return 1;
	}

	if (!IFileManager::Get().DirectoryExists(*Args.InputDir))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: input directory does not exist: %ls", *Args.InputDir);
		return 1;
	}

	FUploadPlan Plan;
	TArray<uint8> BaselineData;
	if (!BuildUploadPlan(Args, Plan, BaselineData))
	{
		return 1;
	}

	if (Plan.bNothingToPublish)
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: publish plan is NoOp; nothing to publish");
		return 0;
	}

	UE::FS3ClientCredentials Credentials;
	if (!LoadCredentials(Args, Credentials))
	{
		return 1;
	}

	// FS3Client resolves a non-empty Region to the global s3.amazonaws.com endpoint and signs with
	// that region, which is correct for the us-east-1 bucket ASD publishes to.
	UE::FS3ClientConfig Config;
	Config.Region = Args.Region;
	UE::FS3Client Client(Config, Credentials);

	FString BaselineETag;
	if (Plan.bHasBaseline && !VerifyRemoteBaseline(Client, Args, Plan.Manifest.ObjectKey, BaselineData, BaselineETag))
	{
		return 1;
	}

	if (!UploadItems(Client, Args, Plan.PSDBs))
	{
		return 1;
	}

	// Publish the manifest only after all payload uploads succeed.
	if (!PublishManifest(Client, Args.Bucket, Plan.Manifest, BaselineETag))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "uploadpsdbs: uploaded %d PSDB file(s) and manifest.json to s3://%ls/%ls",
		Plan.PSDBs.Num(), *Args.Bucket, *Args.UploadPath);

	return 0;
}

} // namespace ASDTool
