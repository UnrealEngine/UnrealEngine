// Copyright Epic Games, Inc. All Rights Reserved.

#include "OplogManifestDiffOperation.h"
#include "ZenOplogDiffLogging.h"
#include "Experimental/DiffCompactBinary.h"
#include "Experimental/ZenOplogDiff.h"
#include "Async/TaskGraphInterfaces.h"

FOplogManifestDiff::FOplogManifestDiff(FString Manifest1, FString Manifest2)
	: ManifestToDiff1(Manifest1)
	, ManifestToDiff2(Manifest2)
{
}

IOplogDiffOperation::ERunningState FOplogManifestDiff::Run()
{
	if (!LoadManifests())
	{
		UE_LOG(LogZenOplogDiffTool, Error, TEXT("Failed to load manifests"));
		return ERunningState::Error;
	}
	UE_LOG(LogZenOplogDiffTool, Display, TEXT("Diffing oplogs..."));
	DiffResults = DiffManifests(Manifest1, Manifest2);

	return ERunningState::Success;
}

bool FOplogManifestDiff::LoadManifests()
{
	UE_LOG(LogZenOplogDiffTool, Display, TEXT("Loading oplogs..."));
	FGraphEventArray LoadingTasks;
	TAtomic<bool> bLoadedOk = true;
	LoadingTasks.Add(FFunctionGraphTask::CreateAndDispatchWhenReady([this, &bLoadedOk]()
	{
		UE::FLoadOplogManifestResult LoadedManifest1 = UE::LoadOplogManifestFromFile(ManifestToDiff1);
		if (LoadedManifest1.Result != UE::FLoadOplogManifestResult::EStatus::Ok)
		{
			UE_LOG(LogZenOplogDiffTool, Error, TEXT("Failed to load manifest from file %s"), *ManifestToDiff1);
			bLoadedOk = false;
		}
		else
		{
			Manifest1 = MoveTemp(*LoadedManifest1.Manifest);
		}
	}));
	LoadingTasks.Add(FFunctionGraphTask::CreateAndDispatchWhenReady([this, &bLoadedOk]()
	{
		UE::FLoadOplogManifestResult LoadedManifest2 = UE::LoadOplogManifestFromFile(ManifestToDiff2);
		if (LoadedManifest2.Result != UE::FLoadOplogManifestResult::EStatus::Ok)
		{
			UE_LOG(LogZenOplogDiffTool, Error, TEXT("Failed to load manifest from file %s"), *ManifestToDiff2);
			bLoadedOk = false;
		}
		else
		{
			Manifest2 = MoveTemp(*LoadedManifest2.Manifest);
		}
	}));
	FTaskGraphInterface::Get().WaitUntilTasksComplete(LoadingTasks);

	return bLoadedOk;
}
