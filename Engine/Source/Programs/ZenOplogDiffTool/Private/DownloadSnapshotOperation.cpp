// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownloadSnapshotOperation.h"
#include "ZenOplogDiffLogging.h"

FDownloadSnapshot::FDownloadSnapshot(const UE::FZenSnapshotDescriptor& Descriptor, bool DownloadAsJson, FStringView OutputRoot)
	: SnapshotDescriptor(Descriptor)
	, OutputDirectory(OutputRoot)
	, DownloadManifestAsJson(DownloadAsJson)
{
}

IOplogDiffOperation::ERunningState FDownloadSnapshot::Run()
{
	UE::FDownloadOplogManifestResult DownloadResult = DownloadOplogManifest(SnapshotDescriptor, OutputDirectory, DownloadManifestAsJson);
	if (DownloadResult.Result == UE::FDownloadOplogManifestResult::EStatus::Error)
	{
		UE_LOG(LogZenOplogDiffTool, Error, TEXT("Failed to download an oplog manifest!"));
		return ERunningState::Error;
	}
	else
	{
		DownloadedManifest = DownloadResult.DownloadedFilename;
		UE_LOG(LogZenOplogDiffTool, Display, TEXT("Snapshot downloaded to \"%s\""), *DownloadResult.DownloadedFilename);
	}

	return ERunningState::Success;
}
