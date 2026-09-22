// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ASDToolCommands.h"
#include "Utils/ASDToolUtil.h"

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
	int32   MaxConcurrentUploads = DefaultMaxConcurrentUploads;
};

// One file to upload: where it is on disk, and the S3 object key it lands under.
struct FUploadItem
{
	FString LocalPath;
	FString ObjectKey;
};

// The manifest is the commit point: it is uploaded only after every PSDB it references is live.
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
	UE_LOGF(LogASDTool, Display, "    -MaxConcurrentUploads=<n>   Simultaneous uploads (default: %d)", DefaultMaxConcurrentUploads);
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
	FParse::Value(CmdLine, TEXT("-MaxConcurrentUploads="), OutArgs.MaxConcurrentUploads);

	auto MissingArg = [](const TCHAR* Name) -> bool
	{
		PrintUploadUsage();
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: %ls is required", Name);
		return false;
	};

	if (OutArgs.InputDir.IsEmpty())           { return MissingArg(TEXT("-InputDir"));           }
	if (OutArgs.Bucket.IsEmpty())             { return MissingArg(TEXT("-Bucket"));             }
	if (OutArgs.UploadPath.IsEmpty())         { return MissingArg(TEXT("-UploadPath"));         }
	if (OutArgs.Region.IsEmpty())             { return MissingArg(TEXT("-Region"));             }
	if (OutArgs.CredentialsFile.IsEmpty())    { return MissingArg(TEXT("-CredentialsFile"));    }
	if (OutArgs.CredentialsProfile.IsEmpty()) { return MissingArg(TEXT("-CredentialsProfile")); }

	// Normalize so relative paths can be derived by prefix removal, and so the prefix never
	// contributes an empty key segment.
	FPaths::NormalizeDirectoryName(OutArgs.InputDir);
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
// File discovery: manifest.json plus every PSDB, keyed relative to the input directory so the
// uploaded layout matches the on-disk layout the manifest refers to.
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

static bool BuildUploadPlan(const FUploadPSDBsArgs& Args, FUploadPlan& OutPlan)
{
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*Args.InputDir))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: input directory does not exist: %ls", *Args.InputDir);
		return false;
	}

	// The runtime resolves payloads through the manifest, so a missing manifest is fatal rather
	// than an empty upload.
	const FString ManifestPath = Args.InputDir / TEXT("manifest.json");
	if (!FileManager.FileExists(*ManifestPath))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: manifest.json does not exist: %ls", *ManifestPath);
		return false;
	}

	if (!MakeUploadItem(Args, ManifestPath, OutPlan.Manifest))
	{
		return false;
	}

	TArray<FString> PSDBFiles;
	FileManager.FindFilesRecursive(PSDBFiles, *Args.InputDir, TEXT("*.psdb"), true, false);

	// Compile scratch lives in a Temp directory beside each job output, and a failed run
	// deliberately preserves it for diagnosis. Those shards are not publishable artifacts, so
	// the sweep must skip them rather than upload a partial PSDB as if it were final.
	//
	// The match is against the InputDir-relative path, never the absolute one: a publish root may
	// itself sit below a directory named Temp (build agents and workspace roots commonly do), and
	// testing the full path there would silently discard every artifact.
	const FString TempSegment = FString(ASDTool::CompileTempDirectoryName) + TEXT("/");
	const FString NestedTempSegment = TEXT("/") + TempSegment;
	int32 NumTransientSkipped = 0;
	PSDBFiles.RemoveAll([&](const FString& PSDBPath)
	{
		FString RelativePath = PSDBPath;
		RelativePath.ReplaceInline(TEXT("\\"), TEXT("/"));
		FString RootPath = Args.InputDir;
		RootPath.ReplaceInline(TEXT("\\"), TEXT("/"));
		if (!RelativePath.RemoveFromStart(RootPath))
		{
			// Outside InputDir: leave it for MakeUploadItem to reject with a specific error.
			return false;
		}
		RelativePath.RemoveFromStart(TEXT("/"));
		if (!RelativePath.StartsWith(TempSegment) && !RelativePath.Contains(NestedTempSegment))
		{
			return false;
		}
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: skipping transient compile shard '%ls'", *PSDBPath);
		++NumTransientSkipped;
		return true;
	});
	if (NumTransientSkipped > 0)
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: skipped %d transient compile shard(s)", NumTransientSkipped);
	}

	if (PSDBFiles.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: no PSDB files found in input directory: %ls", *Args.InputDir);
		return false;
	}

	OutPlan.PSDBs.Reserve(PSDBFiles.Num());
	for (const FString& PSDBPath : PSDBFiles)
	{
		FUploadItem& Item = OutPlan.PSDBs.AddDefaulted_GetRef();
		if (!MakeUploadItem(Args, PSDBPath, Item))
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
		.ObjectData = FMemoryView(Data.GetData(), Data.Num())
	});

	if (!Response.IsOk())
	{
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

	FUploadPlan Plan;
	if (!BuildUploadPlan(Args, Plan))
	{
		return 1;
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

	if (!UploadItems(Client, Args, Plan.PSDBs))
	{
		return 1;
	}

	// Publish the manifest last: until it lands, no runtime can resolve payloads that are still
	// uploading, and a failed run leaves the previous manifest intact.
	if (!UploadItem(Client, Args.Bucket, Plan.Manifest))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display, "uploadpsdbs: uploaded %d PSDB file(s) and manifest.json to s3://%ls/%ls",
		Plan.PSDBs.Num(), *Args.Bucket, *Args.UploadPath);

	return 0;
}

} // namespace ASDTool
