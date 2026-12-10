// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Publish/PSDBUpload.h"

#include "Commands/ASDToolCommands.h"
#include "ASDPSDBManifest.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/ThreadSafeCounter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Publish/OnDemandExport.h"
#include "Publish/PSDBChunking.h"
#include "S3/S3Client.h"
#include "Setup/ASDPublishPlan.h"
#include "Ssl.h"
#include "Utils/ASDToolUtil.h"

namespace ASDTool
{

// Uploads the compiled PSDB set and its manifest to S3 through the shared S3Client module (SigV4
// over cURL) rather than the AWS CLI, so the S3 details stay inside the tool instead of the graph.

// S3 rejects a single PUT above 5 GiB and this tool does not implement multipart upload, but the
// stored artifact is buffered in a 32-bit TArray first, so MAX_int32 is the binding limit. PSDBs
// are far smaller than this, so exceeding it means something upstream went wrong. Raising the cap
// requires a 64-bit upload buffer and the matching S3 client work; both are out of scope here.
static constexpr uint64 MaxSingleUploadSize = uint64(MAX_int32);

//--------------------------------------------------------------------------------------------------
// Upload planning: publish only manifest-listed artifacts, never unlisted outputs or compile scratch.
//--------------------------------------------------------------------------------------------------

static bool MakeUploadItem(const FPSDBUploadConfig& Args, const FString& FilePath, FPSDBUploadItem& OutItem)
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

static bool LoadManifestFile(const FString& FilePath, TArray<uint8>& OutData, ASDCore::FASDPSDBManifest& OutManifest)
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
static bool VerifyArtifactIdentity(const FPSDBUploadItem& Item, const ASDCore::FASDPSDBManifestEntry& Entry)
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

bool SelectCompleteGroups(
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
		const FString Name = ASDCore::GetASDPSDBLogicalFilename(Entry);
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
bool BuildPSDBUploadPlan(const FPSDBUploadConfig& Args, FPSDBUploadPlan& OutPlan, TArray<uint8>& OutBaselineData)
{
	OutPlan = FPSDBUploadPlan();
	OutBaselineData.Reset();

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
		if (Delta.Files.IsEmpty())
		{
			// An install-on-demand library whose jobs had no entries: publish an empty manifest so any previous
			// public manifest is replaced rather than left pointing to stale TOCs.
			UE_LOGF(LogASDTool, Display, "uploadpsdbs: the delta publishes no files; publishing an empty manifest");
			for (const FASDPublishPlanGroup& Group : PublishPlan.Groups)
			{
				CompleteGroups.Add(ASDCore::FASDPSDBGroupKey(Group.AdapterFamily, Group.ABI));
			}
		}
		else
		{
			UE_LOGF(LogASDTool, Error, "uploadpsdbs: no planned group is complete; nothing published");
			return false;
		}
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
	// A reused bpt entry implies its chunks: the remote manifest.json, uploaded last, only lists
	// entries whose upload completed.
	TSet<TTuple<ASDCore::EASDPSDBArtifactKind, FString, FIoHash>> BaselineArtifacts;
	for (const ASDCore::FASDPSDBManifestEntry& Entry : Baseline.Files)
	{
		BaselineArtifacts.Add(MakeTuple(Entry.Kind, Entry.Path, Entry.ArtifactId));
	}
	for (const ASDCore::FASDPSDBManifestEntry& Entry : FinalManifest.Files)
	{
		if (BaselineArtifacts.Contains(MakeTuple(Entry.Kind, Entry.Path, Entry.ArtifactId)))
		{
			continue;
		}
		FPSDBUploadItem Item;
		if (!MakeUploadItem(Args, Args.InputDir / Entry.Path, Item) || !VerifyArtifactIdentity(Item, Entry))
		{
			return false;
		}
		if (Entry.Kind == ASDCore::EASDPSDBArtifactKind::OnDemand)
		{
			// Partition keys mirror the chunks folder next to the TOC, where the client resolves them. The
			// manifest.json uploaded last is what makes the TOC and its partitions reachable.
			TArray<OnDemandExport::FContainerPartition> Partitions;
			if (!OnDemandExport::ListContainerPartitions(Item.LocalPath, Partitions))
			{
				return false;
			}
			for (const OnDemandExport::FContainerPartition& Partition : Partitions)
			{
				// Keys are content hashes put with IfNoneMatch, so a damaged partition uploaded once would stay
				FIoHash PartitionHash;
				int64 PartitionSize = 0;
				if (!ASDCore::HashFileContents(Partition.Path, PartitionHash, PartitionSize)
					|| PartitionHash != Partition.Hash || PartitionSize != Partition.Size)
				{
					UE_LOGF(LogASDTool, Error, "uploadpsdbs: partition '%ls' does not match the TOC that names it", *Partition.Path);
					return false;
				}
				if (!MakeUploadItem(Args, Partition.Path, OutPlan.PSDBs.AddDefaulted_GetRef()))
				{
					return false;
				}
				++OutPlan.NumOnDemandPartitions;
			}
			OutPlan.PSDBs.Add(MoveTemp(Item));
			++OutPlan.NumOnDemandTocs;
			continue;
		}
		if (Entry.Kind != ASDCore::EASDPSDBArtifactKind::Bpt)
		{
			OutPlan.PSDBs.Add(MoveTemp(Item));
			++OutPlan.NumWholeFiles;
			continue;
		}

		// Chunk keys mirror the local package layout under the .manifest's directory, which is where the
		// client's BuildPatchServices installer fetches them from.
		TArray<FString> ChunkPaths;
		if (!ListPSDBPackageChunks(Item.LocalPath, ASDCore::GetASDPSDBLogicalFilename(Entry), ChunkPaths))
		{
			return false;
		}
		OutPlan.PSDBs.Add(MoveTemp(Item));
		++OutPlan.NumBptManifests;
		for (const FString& ChunkPath : ChunkPaths)
		{
			if (!MakeUploadItem(Args, ChunkPath, OutPlan.PSDBs.AddDefaulted_GetRef()))
			{
				return false;
			}
			++OutPlan.NumBptChunks;
		}
	}
	UE_LOGF(LogASDTool, Display, "uploadpsdbs: %d whole-file PSDB(s), %d bpt package(s) with %d chunk(s), %d on-demand container(s) with %d partition(s) to upload",
		OutPlan.NumWholeFiles, OutPlan.NumBptManifests, OutPlan.NumBptChunks, OutPlan.NumOnDemandTocs, OutPlan.NumOnDemandPartitions);
	return true;
}

//--------------------------------------------------------------------------------------------------
// Upload
//--------------------------------------------------------------------------------------------------

static bool UploadItem(UE::FS3Client& Client, const FString& Bucket, const FPSDBUploadItem& Item)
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
		.Key        = EncodeS3ObjectKeyForUrl(Item.ObjectKey),
		.ObjectData = FMemoryView(Data.GetData(), Data.Num()),
		.IfNoneMatch = TEXT("*")
	});

	if (!Response.IsOk())
	{
		// Existing payloads are immutable; identical bytes also reconcile an ambiguously successful PUT.
		FS3ObjectData Current;
		FString ReadError;
		if (ReadS3Object(Client, Bucket, Item.ObjectKey, Current, ReadError)
			&& MakeMemoryView(Data).EqualBytes(Current.Body.GetView()))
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
static bool UploadItems(UE::FS3Client& Client, const FPSDBUploadConfig& Args, const TArray<FPSDBUploadItem>& Items)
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

// The manifest is published only after all its payloads, so a remote copy equal to it means an earlier attempt of
// this same publish finished. A per-library retry then passes libraries that were published before another failed.
static bool IsManifestAlreadyPublished(UE::FS3Client& Client, const FString& Bucket, const FPSDBUploadItem& Manifest)
{
	TArray<uint8> Data;
	FS3ObjectData Remote;
	FString ReadError;
	return FFileHelper::LoadFileToArray(Data, *Manifest.LocalPath)
		&& ReadS3Object(Client, Bucket, Manifest.ObjectKey, Remote, ReadError)
		&& MakeMemoryView(Data).EqualBytes(Remote.Body.GetView());
}

// Verify baseline bytes against the origin and return their ETag for the conditional manifest PUT.
static bool VerifyRemoteBaseline(
	UE::FS3Client& Client,
	const FPSDBUploadConfig& Args,
	const FString& ManifestKey,
	const TArray<uint8>& LocalBaselineData,
	FString& OutETag)
{
	FS3ObjectData Remote;
	FString ReadError;
	if (!ReadS3Object(Client, Args.Bucket, ManifestKey, Remote, ReadError))
	{
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: remote baseline manifest is missing or unreadable at 's3://%ls/%ls': %ls",
			*Args.Bucket, *ManifestKey, *ReadError);
		return false;
	}

	if (!MakeMemoryView(LocalBaselineData).EqualBytes(Remote.Body.GetView()))
	{
		UE_LOGF(LogASDTool, Error,
			"uploadpsdbs: local baseline '%ls' is stale; it does not match 's3://%ls/%ls'. Re-fetch the manifest and rerun from setup.",
			*Args.ExistingManifest, *Args.Bucket, *ManifestKey);
		return false;
	}

	OutETag = Remote.ETag;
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
static bool PublishManifest(UE::FS3Client& Client, const FString& Bucket, const FPSDBUploadItem& Manifest, const FString& BaselineETag)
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
		.Key        = EncodeS3ObjectKeyForUrl(Manifest.ObjectKey),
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

	FS3ObjectData Current;
	FString ReadError;
	if (ReadS3Object(Client, Bucket, Manifest.ObjectKey, Current, ReadError)
		&& MakeMemoryView(Data).EqualBytes(Current.Body.GetView()))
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

int32 RunPSDBUpload(const FPSDBUploadConfig& Args)
{
	// Load the SSL module here, on the game thread. FSslModule::Get() asserts IsInGameThread() only
	// while the module is still unloaded, because it lazily calls FModuleManager::LoadModuleChecked.
	// The uploads below run through ParallelFor, and S3Client's SSL context callback is the first
	// thing that would touch the module, so without this warm-up that load lands on a worker thread.
	FSslModule::Get();

	if (Args.MaxConcurrentUploads < 1 || Args.MaxConcurrentUploads > 64)
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: MaxConcurrentUploads must be between 1 and 64 (got %d)", Args.MaxConcurrentUploads);
		return 1;
	}

	if (!IFileManager::Get().DirectoryExists(*Args.InputDir))
	{
		UE_LOGF(LogASDTool, Error, "uploadpsdbs: input directory does not exist: %ls", *Args.InputDir);
		return 1;
	}

	FPSDBUploadPlan Plan;
	TArray<uint8> BaselineData;
	if (!BuildPSDBUploadPlan(Args, Plan, BaselineData))
	{
		return 1;
	}

	if (Plan.bNothingToPublish)
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: nothing to publish");
		return 0;
	}

	UE::FS3ClientCredentials Credentials;
	if (!LoadS3Credentials(Args.CredentialsFile, Args.CredentialsProfile, TEXT("uploadpsdbs"), Credentials))
	{
		return 1;
	}

	// FS3Client resolves a non-empty Region to the global s3.amazonaws.com endpoint and signs with
	// that region, which is correct for the us-east-1 bucket ASD publishes to.
	UE::FS3ClientConfig Config;
	Config.Region = Args.Region;
	UE::FS3Client Client(Config, Credentials);

	if (Plan.bHasBaseline && IsManifestAlreadyPublished(Client, Args.Bucket, Plan.Manifest))
	{
		UE_LOGF(LogASDTool, Display, "uploadpsdbs: 's3://%ls/%ls' already holds this manifest; nothing left to publish",
			*Args.Bucket, *Plan.Manifest.ObjectKey);
		return 0;
	}

	FString BaselineETag;
	if (Plan.bHasBaseline && !VerifyRemoteBaseline(Client, Args, Plan.Manifest.ObjectKey, BaselineData, BaselineETag))
	{
		return 1;
	}

	if (!Plan.PSDBs.IsEmpty() && !UploadItems(Client, Args, Plan.PSDBs))
	{
		return 1;
	}

	// Publish the manifest only after all payload uploads succeed.
	if (!PublishManifest(Client, Args.Bucket, Plan.Manifest, BaselineETag))
	{
		return 1;
	}

	UE_LOGF(LogASDTool, Display,
		"uploadpsdbs: uploaded %d object(s) (%d whole-file PSDB(s), %d bpt package(s), %d chunk(s)) and manifest.json to s3://%ls/%ls",
		Plan.PSDBs.Num(), Plan.NumWholeFiles, Plan.NumBptManifests, Plan.NumBptChunks, *Args.Bucket, *Args.UploadPath);

	return 0;
}

} // namespace ASDTool
