// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ASDPSDBManifest.h"

namespace ASDCore
{
	
struct FLocalAdapterInfo;
struct FApplicationDesc;

/** One manifest artifact selected for the local adapter. */
struct FASDPSDBDownloadArtifact
{
	FASDPSDBManifestEntry Entry;
	FString ArtifactUrl;
	FString InstalledPath;      // DestinationDirectory / filename from Entry.Path
	bool bUpdateRequired = false;
};

struct FASDPSDBDownloadPlan
{
	FASDPSDBManifest Manifest;
	TArray<FASDPSDBDownloadArtifact> Artifacts;
	FString DestinationDirectory;
	FString SelectedAdapterFamily;
};

/** Parse a manifest, create DestinationDirectory if needed, and resolve compatible artifacts. */
ASDCORE_API bool ResolvePSDBDownloadPlan(
	TConstArrayView<uint8> ManifestData,
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory,
	FASDPSDBDownloadPlan& OutPlan,
	FString& OutError);

/** Finalization outcome. AlreadyCurrent and Succeeded leave the artifact usable. */
enum class EASDPSDBFinalizeStatus : uint8
{
	AlreadyCurrent,
	Succeeded,
	ArtifactReadFailed,
	ArtifactIntegrityFailed,
	DecompressionFailed,
	PSDBReadFailed,
	PSDBIntegrityFailed,
	InstallFailed,
	InstalledButUnrecorded
};

/** Detailed result for validation, installation, and sidecar recording. */
struct FASDPSDBFinalizeResult
{
	EASDPSDBFinalizeStatus Status = EASDPSDBFinalizeStatus::ArtifactReadFailed;
	FString Error;

	/** True when the installed state is usable; InstalledButUnrecorded requires caller handling. */
	bool IsSuccess() const
	{
		return Status == EASDPSDBFinalizeStatus::AlreadyCurrent || Status == EASDPSDBFinalizeStatus::Succeeded;
	}
};

/** Validate, install, and record one downloaded artifact, distinguishing failure stages.
 *  Decompression modifies the input in place. Installation moves it and may delete it on failure.
 *  The caller owns cleanup of any remaining input file. */
ASDCORE_API FASDPSDBFinalizeResult FinalizePSDBDownload(
	const FASDPSDBDownloadPlan& Plan,
	const FASDPSDBDownloadArtifact& Artifact,
	const FString& DownloadedArtifactPath);

/** Blocking HTTP GET. Completes on the HTTP thread; the caller sleeps until then.
 *  Must not be called from the HTTP thread (would deadlock until timeout).
 *  A non-positive timeout uses ASDCore's default. OutResponseCode, when given, receives the HTTP
 *  status, or 0 when no response arrived. */
ASDCORE_API bool DownloadUrlBlocking(
	const FString& Url,
	TArray<uint8>& OutData,
	FString& OutError,
	double TimeoutSeconds = 0.0,
	int32* OutResponseCode = nullptr);

/** Replace DestinationPath with SourcePath. MoveFile cannot overwrite, so an existing destination
 *  is moved aside as .bak and restored if the install fails. Not crash-safe between those two steps. */
ASDCORE_API bool ReplaceFileWithBackup(
	const FString& DestinationPath,
	const FString& SourcePath,
	FString& OutError);

/** Download and install all required artifacts. Continues after artifact failures and returns false if any fail. */
ASDCORE_API bool DownloadPSDBForLocalAdapter(
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory);

}
