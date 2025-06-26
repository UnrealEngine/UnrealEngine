// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextSkeletalMeshComponentLibrary.h"
#include "Components/SkeletalMeshComponent.h"

FAnimNextGraphReferencePose UAnimNextSkeletalMeshComponentLibrary::GetReferencePose(USkeletalMeshComponent* InComponent)
{
	UE::UAF::FDataHandle RefPoseHandle = UE::UAF::FDataRegistry::Get()->GetOrGenerateReferencePose(InComponent);
	return FAnimNextGraphReferencePose(RefPoseHandle);
}
