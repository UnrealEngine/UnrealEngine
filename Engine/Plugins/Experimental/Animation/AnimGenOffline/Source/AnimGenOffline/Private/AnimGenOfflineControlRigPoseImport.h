// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "AnimGenOfflineControlRigAuthoring.h"

struct FReferenceSkeleton;
class UControlRig;
class URigHierarchy;
class USkeletalMesh;
class UAnimGenOfflinePoseGenerator;
class FText;

namespace UE::AnimGenOffline
{
	// Shared imported bones must have matching parent chains for local pose transfer. Extra branches are allowed.
	bool IsRigHierarchyCompatible(const URigHierarchy& Hierarchy, const FReferenceSkeleton& Skeleton, FText& OutError);
	void RebaseControlRigPose(TArrayView<FTransform> ComponentSpacePose,
		const FTransform& SourceComponentTransform, const FTransform& TargetComponentTransform);
	void ConfigureMannequinPoseImport(UControlRig& ControlRig);
	bool ApplyControlRigPose(
		UControlRig& ControlRig,
		const USkeletalMesh& Mesh,
		TConstArrayView<FTransform> ComponentSpacePose,
		FText& OutError,
		const UAnimGenOfflinePoseGenerator* Generator,
		FControlRigPoseImportState* ImportState = nullptr);
}
