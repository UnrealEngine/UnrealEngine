// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorPosePublisherOutputAdapter.h"

#include "Async/UniqueLock.h"
#include "Engine/SkeletalMesh.h"
#include "MeshEntityComponentImpl_Skinned.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorPosePublisherOutputAdapter)

void FActorPosePublisherOutputAdapter::SetTarget(FMeshEntityComponentImpl_Skinned& InTarget)
{
	UE::TUniqueLock Lock(TargetMutex);
	Target = &InTarget;
	Mesh = Cast<USkeletalMesh>(InTarget.GetSkinnedAsset());
}

void FActorPosePublisherOutputAdapter::ClearTarget()
{
	UE::TUniqueLock Lock(TargetMutex);
	Target = nullptr;
}

UE::UAF::ISystemOutputAdapter::FInputData FActorPosePublisherOutputAdapter::GetInputData() const
{
	UE::TUniqueLock Lock(TargetMutex);
	if (Target != nullptr)
	{
		const FInputData InputData = Target->GetInputData();
		LastLOD = InputData.LOD;
		return InputData;
	}
	return FInputData(Mesh.Get(), LastLOD);
}

void FActorPosePublisherOutputAdapter::SignalOutputWritten(const UE::UAF::FModuleTaskContext& InContext)
{
	UE::TUniqueLock Lock(TargetMutex);
	if (Target != nullptr)
	{
		Target->SignalOutputWritten(InContext);
	}
}

void FActorPosePublisherOutputAdapter::SignalOutputFinalized(const UE::UAF::FModuleTaskContext& InContext)
{
	UE::TUniqueLock Lock(TargetMutex);
	if (Target != nullptr)
	{
		Target->SignalOutputFinalized(InContext);
	}
}
