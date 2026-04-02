// Copyright Epic Games, Inc. All Rights Reserved.

#include "LoadSnapshotDescriptorOperation.h"
#include "ZenOplogDiffLogging.h"

FLoadSnapshotDescriptor::FLoadSnapshotDescriptor(FStringView SnapshotJson)
	: SnapshotJsonPath(SnapshotJson)
{
}

IOplogDiffOperation::ERunningState FLoadSnapshotDescriptor::Run()
{
	UE_LOG(LogZenOplogDiffTool, Verbose, TEXT("Parsing snapshot descriptors from %s"), *SnapshotJsonPath);
	LoadedSnapshots = UE::ParseSnapshotDescriptorFromJson(SnapshotJsonPath);
	return LoadedSnapshots.Num() > 0 ? ERunningState::Success : ERunningState::Error;
}
