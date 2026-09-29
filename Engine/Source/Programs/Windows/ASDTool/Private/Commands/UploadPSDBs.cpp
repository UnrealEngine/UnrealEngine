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
//          [-Update -ExistingManifest=<baseline-file>]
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
	int32   MaxConcurrentUploads = DefaultMaxConcurrentUploads;
	bool    bUpdate = false;
};

// One file to upload: where it is on disk, and the S3 object key it lands under.
struct FUploadItem
{
	FString LocalPath;
	FString ObjectKey;
};

// Payloads come from the input manifest; updates publish a merged manifest last.
struct FUploadPlan
{
	TArray<FUploadItem> PSDBs;
	FUploadItem         Manifest;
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
	UE_LOGF(LogASDTool, Display, "    -Update                      Merge this delta into the existing manifest at UploadPath");
	UE_LOGF(LogASDTool, Display, "    -ExistingManifest=<file>     Local baseline manifest required with -Update");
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
	FParse::Value(CmdLine, TEXT("-MaxConcurrentUploads="), OutArgs.MaxConcurrentUploads);
	OutArgs.bUpdate = FParse::Param(CmdLine, TEXT("Update"));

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
	if (OutArgs.bUpdate && OutArgs.ExistingManifest.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: -Update requires -ExistingManifest");
		return false;
	}
	if (!OutArgs.bUpdate && !OutArgs.ExistingManifest.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: -ExistingManifest is only valid with -Update");
		return false;
	}

	// Normalize so relative paths can be derived by prefix removal, and so the prefix never
	// contributes an empty key segment.
	FPaths::NormalizeDirectoryName(OutArgs.InputDir);
	if (OutArgs.bUpdate)
	{
		OutArgs.ExistingManifest = FPaths::ConvertRelativePathToFull(OutArgs.ExistingManifest);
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

// Upload only input-manifest artifacts; updates retain baseline entries without revalidating their payloads.
// An empty update schedules no uploads.
static bool BuildUploadPlan(const FUploadPSDBsArgs& Args, FUploadPlan& OutPlan, TArray<uint8>& OutBaselineData)
{
	const FString ManifestPath = Args.InputDir / TEXT("manifest.json");
	ASDCore::FASDPSDBManifest Manifest;
	TArray<uint8> ManifestData;
	if (!LoadManifestFile(ManifestPath, ManifestData, Manifest))
	{
		return false;
	}

	OutPlan.Manifest.LocalPath = ManifestPath;
	OutPlan.Manifest.ObjectKey = Args.UploadPath / TEXT("manifest.json");

	if (Args.bUpdate)
	{
		ASDCore::FASDPSDBManifest Baseline;
		if (!LoadManifestFile(Args.ExistingManifest, OutBaselineData, Baseline))
		{
			return false;
		}
		if (Manifest.Files.IsEmpty())
		{
			return true;
		}

		ASDCore::FASDPSDBManifest MergedManifest;
		FString Error;
		if (!ASDCore::MergeASDPSDBManifests(Baseline, Manifest, MergedManifest, Error))
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: cannot merge baseline and delta manifests: %ls", *Error);
			return false;
		}

		// Keep the merged manifest beside the delta for inspection.
		OutPlan.Manifest.LocalPath = Args.InputDir / TEXT("manifest.merged.json");
		if (!ASDCore::WriteASDPSDBManifest(OutPlan.Manifest.LocalPath, MergedManifest, Error))
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: failed to write merged manifest: %ls", *Error);
			return false;
		}
	}
	else if (Manifest.Files.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: manifest lists no PSDBs; refusing to publish it: %ls", *ManifestPath);
		return false;
	}

	OutPlan.PSDBs.Reserve(Manifest.Files.Num());
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Manifest.Files)
	{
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
			"uploadpsdbs: local baseline '%ls' is stale; it does not match 's3://%ls/%ls'. Re-fetch the manifest.",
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
		"uploadpsdbs: failed to publish 's3://%ls/%ls': %ls. If another publisher changed the manifest, re-fetch it and rerun as an update.",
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

	if (Plan.PSDBs.IsEmpty())
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: update delta is empty; nothing to publish");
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
	if (Args.bUpdate && !VerifyRemoteBaseline(Client, Args, Plan.Manifest.ObjectKey, BaselineData, BaselineETag))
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
