// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ASDPSDBManifest.h"

namespace ASDTool
{

struct FASDPublishPlan;

// Matches the IAS uploader's default concurrency (FUploadSettings::MaxConcurrentUploads).
inline constexpr int32 DefaultMaxConcurrentUploads = 16;

struct FPSDBUploadConfig
{
	FString InputDir;              // Normalized directory holding manifest.json and PSDBData/
	FString Bucket;
	FString UploadPath;            // S3 key prefix without leading or trailing '/'
	FString Region;
	FString CredentialsFile;
	FString CredentialsProfile;
	FString ExistingManifest;      // Local baseline; required for Update and Replace plans
	FString PublishPlanPath;
	int32   MaxConcurrentUploads = DefaultMaxConcurrentUploads;
};

// One file to upload: where it is on disk, and the S3 object key it lands under.
struct FPSDBUploadItem
{
	FString LocalPath;
	FString ObjectKey;
};

// Payloads are final-manifest entries absent from the baseline; the final manifest is published last.
struct FPSDBUploadPlan
{
	TArray<FPSDBUploadItem> PSDBs;
	FPSDBUploadItem         Manifest;
	int32                   NumWholeFiles = 0;          // kind=psdb artifacts in PSDBs
	int32                   NumBptManifests = 0;        // kind=bpt .manifest files in PSDBs
	int32                   NumBptChunks = 0;           // Chunks of those packages in PSDBs
	int32                   NumOnDemandTocs = 0;        // kind=ondemand TOC files in PSDBs
	int32                   NumOnDemandPartitions = 0;  // Partitions of those containers in PSDBs
	bool                    bNothingToPublish = false;  // NoOp plan
	bool                    bHasBaseline = false;       // Publish conditionally on the verified baseline ETag
};

// Missing outputs withhold a group; duplicate or unplanned outputs fail the publish.
bool SelectCompleteGroups(
	const FASDPublishPlan& PublishPlan,
	const ASDCore::FASDPSDBManifest& Delta,
	ASDCore::FASDPSDBManifest& OutCompleteDelta,
	TSet<ASDCore::FASDPSDBGroupKey>& OutCompleteGroups);

// Reads the delta, plan and baseline from disk, writes manifest.merged.json beside the delta and
// selects the payloads to upload. Performs no network access. Resets outputs on entry;
// outputs are usable only when the function returns true.
bool BuildPSDBUploadPlan(const FPSDBUploadConfig& Config, FPSDBUploadPlan& OutPlan, TArray<uint8>& OutBaselineData);

// Plans, uploads payloads and publishes the manifest conditionally. Returns the process exit code.
// Rejects MaxConcurrentUploads outside [1, 64] before planning or network access.
int32 RunPSDBUpload(const FPSDBUploadConfig& Config);

} // namespace ASDTool
