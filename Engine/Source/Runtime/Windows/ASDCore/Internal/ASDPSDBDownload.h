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

/** Validate, install, and record one downloaded artifact. Returns false on any failure. */
ASDCORE_API bool FinalizePSDBDownload(
	const FASDPSDBDownloadPlan& Plan,
	const FASDPSDBDownloadArtifact& Artifact,
	const FString& DownloadedArtifactPath);

/** Download and install all required artifacts. Continues after artifact failures and returns false if any fail. */
ASDCORE_API bool DownloadPSDBForLocalAdapter(
	const FString& ManifestUrl,
	const FApplicationDesc& ExpectedIdentity,
	const FLocalAdapterInfo& LocalAdapter,
	const FString& DestinationDirectory);

}
