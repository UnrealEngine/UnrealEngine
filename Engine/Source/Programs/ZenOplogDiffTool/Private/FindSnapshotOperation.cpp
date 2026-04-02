// Copyright Epic Games, Inc. All Rights Reserved.

#include "FindSnapshotOperation.h"
#include "ZenOplogDiffLogging.h"

IOplogDiffOperation::ERunningState FFindSnapshot::Run()
{
	if (!PendingResult.IsValid())
	{
		PendingResult = UE::FindSnapshotDescriptorForBuild(FindProjectName, FindStream, FindPlatform, FindCommitID, bDisplayAllBuildsFound);
	}
	else if(PendingResult.IsReady())
	{
		FoundSnapshot = PendingResult.Get();
		if (FoundSnapshot)
		{
			UE_LOG(LogZenOplogDiffTool, Display, TEXT("Found matching build:\nHost: %s\nNamespace: %s\nBucket: %s\nBuildID: %s"),
				*FoundSnapshot->CloudHost,
				*FoundSnapshot->Namespace,
				*FoundSnapshot->Bucket,
				*FoundSnapshot->BuildID);
			return ERunningState::Success;
		}
		else
		{
			UE_LOG(LogZenOplogDiffTool, Error, TEXT("Failed to find a matching build"));
			return ERunningState::Error;
		}
	}
	return ERunningState::Running;
}
