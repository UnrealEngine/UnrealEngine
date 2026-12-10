// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ASDPSDBManifest.h"

namespace ASDCore
{
	
struct FLocalAdapterInfo;
struct FApplicationDesc;

/** A manifest together with the CDN directory that served it. Every later download for this
 *  manifest uses the same directory. */
struct FASDPSDBRemoteManifest
{
	FASDPSDBManifest Manifest;

	/** Manifest directory on the serving CDN, ending in '/'. Entry paths are relative to it. */
	FString BaseUrl;
};

/** Download and parse the manifest at ManifestPath (see GetPSDBManifestPath) under each CDN root in
 *  preference order: the non-shipping -ASDCdnRoot= override (comma-separated roots), otherwise the roots
 *  returned by the distribution points endpoint. Transport errors, HTTP errors and malformed manifests
 *  move on to the next root. Discovery and manifest requests share one timeout budget; a non-positive
 *  timeout uses ASDCore's default.
 *
 *  Distribution points endpoint
 *  ----------------------------
 *  Configured per build through ASD.ini [ASD] DistributionPointsUrl (written by the GenerateAsdSodb build
 *  task). It must be https and answer a GET with a UTF-8 JSON object:
 *
 *      { "distributions": [ "https://cdn-a.example.com/", "https://cdn-b.example.com/" ] }
 *
 *  - "distributions" is required: CDN roots in preference order, first preferred.
 *  - Each root must be an https URL with a host and no userinfo, query, fragment, backslash or space.
 *    Invalid roots are skipped, a missing trailing '/' is added, and duplicates are dropped. The request
 *    fails when no usable root remains.
 *  - Other fields are ignored, so the endpoint may return more than this.
 *
 *  The manifest is requested from <root><ManifestPath>. Every later artifact download for that manifest
 *  uses the root that served it. Any HTTPS server can implement the endpoint, including a static JSON
 *  file.
 *
 *  The CDN roots are resolved once per process and shared by every manifest fetch: see FetchPSDBManifest. */
ASDCORE_API bool DownloadPSDBManifest(
	const FString& ManifestPath,
	double TimeoutSeconds,
	FASDPSDBRemoteManifest& OutManifest,
	FString& OutError);

enum class EPSDBManifestFetchResult : uint8
{
	Found,
	/** Every CDN root answered 404: nothing is published at ManifestPath. */
	NotFound,
	/** Anything else: no CDN root, timeout, transport, access (403) or server error, malformed manifest. */
	Failed,
};

/** DownloadPSDBManifest that tells a missing manifest from a failed request. The CDN roots are resolved once per
 *  process; a failed resolve is retried at most once a minute. Each fetch tries the root that last served a manifest first, then
 *  the others in order. Blocking: call it from a worker thread or at boot, never from the HTTP thread. */
ASDCORE_API EPSDBManifestFetchResult FetchPSDBManifest(
	const FString& ManifestPath,
	double TimeoutSeconds,
	FASDPSDBRemoteManifest& OutManifest,
	FString& OutError);

/** One manifest artifact selected for the local adapter. Entry.Path is relative to the manifest
 *  directory; the full URL is built at download time, see GetArtifactUrl. */
struct FASDPSDBDownloadArtifact
{
	FASDPSDBManifestEntry Entry;
	FString InstalledPath;      // DestinationDirectory / GetASDPSDBLogicalFilename(Entry)
	bool bUpdateRequired = false;
};

struct FASDPSDBDownloadPlan
{
	FASDPSDBManifest Manifest;
	TArray<FASDPSDBDownloadArtifact> Artifacts;
	FString DestinationDirectory;
	FString SelectedAdapterFamily;

	/** Manifest directory on the CDN that served the manifest, ending in '/'. */
	FString BaseUrl;
};

/** Full URL of one artifact on the CDN that served the manifest. */
ASDCORE_API FString GetArtifactUrl(const FASDPSDBDownloadPlan& Plan, const FASDPSDBDownloadArtifact& Artifact);

/** Create DestinationDirectory if needed and resolve the artifacts compatible with the local adapter.
 *  RemoteManifest must come from DownloadPSDBManifest: its entries are trusted as already validated,
 *  and artifact URLs are built by appending entry paths to its BaseUrl.
 *  Psdb and Bpt entries compete alike: the highest ABI per logical filename wins. */
ASDCORE_API bool ResolvePSDBDownloadPlan(
	const FASDPSDBRemoteManifest& RemoteManifest,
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

/** Validate one downloaded artifact and decompress it in place, distinguishing failure stages.
 *  Psdb: DownloadedArtifactPath is the fetched object and is checked against ArtifactId/ArtifactSize.
 *  Bpt: ArtifactId/ArtifactSize describe the package .manifest, so the caller must have verified it
 *  before installing; DownloadedArtifactPath is the PSDB file BuildPatchServices reconstructed.
 *  Both kinds are then decompressed if compressed (an uncompressed file is left as is) and checked
 *  against PSDBId/PSDBSize. Returns Succeeded or a validation failure, never an install status. The
 *  caller owns the input file on every exit. */
ASDCORE_API FASDPSDBFinalizeResult VerifyPSDBDownload(
	const FASDPSDBManifestEntry& Entry,
	const FString& DownloadedArtifactPath);

/** VerifyPSDBDownload, then install the result as Artifact.InstalledPath and record it in a sidecar.
 *  Installation moves the input and may delete it on failure. The caller owns cleanup of any
 *  remaining input file. */
ASDCORE_API FASDPSDBFinalizeResult FinalizePSDBDownload(
	const FASDPSDBDownloadPlan& Plan,
	const FASDPSDBDownloadArtifact& Artifact,
	const FString& DownloadedArtifactPath);

/** Blocking HTTP GET. Completes on the HTTP thread; the caller sleeps until then, or until engine exit is
 *  requested. Must not be called from the HTTP thread (would deadlock until timeout).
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

/** Download and install all required artifacts. Continues after artifact failures and returns false if any fail.
 *  Whole-file (psdb) entries only: a bpt entry needs BuildPatchServices, so it is skipped with a Warning and
 *  counts as a failure. A BPT-published manifest therefore needs a downloader that links BuildPatchServices. */
ASDCORE_API bool DownloadPSDBForLocalAdapter(
	const FString& ManifestPath,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory);

}
