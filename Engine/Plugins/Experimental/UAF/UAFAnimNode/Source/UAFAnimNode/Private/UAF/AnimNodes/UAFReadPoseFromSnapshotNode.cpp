// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFReadPoseFromSnapshotNode.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"

namespace UE::UAF
{
	FUAFReadPoseFromSnapshotNode::FUAFReadPoseFromSnapshotNode(FUAFAnimGraphUpdateContext& Context, const FPoseValueBundleSnapshot& InPoseSnapshot)
		: FUAFAnimNode(Context)
		, PoseSnapshot(InPoseSnapshot)
	{
		InitializeAs<FUAFReadPoseFromSnapshotNode>(Context);

		ReadPoseAnimOp.SetPoseSnapshot(&PoseSnapshot);
		SetPostAnimOp(&ReadPoseAnimOp);
	}

#if UAF_TRACE_ENABLED
	FString FUAFReadPoseFromSnapshotNode::GetDebugName() const
	{
		static FString ReadPoseFromSnapshotName("Read Pose From Snapshot");
		return ReadPoseFromSnapshotName;
	}

	UStruct* FUAFReadPoseFromSnapshotNode::GetDebugStruct() const
	{
		return FUAFAnimNodeDesc::StaticStruct();
	}
#endif
}
