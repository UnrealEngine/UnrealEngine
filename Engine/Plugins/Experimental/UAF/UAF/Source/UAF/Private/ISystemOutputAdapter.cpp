// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISystemOutputAdapter.h"
#include "Components/SkeletalMeshComponent.h"

namespace UE::UAF
{
ISystemOutputAdapter::FInputData::FInputData(TNonNullPtr<USkeletalMeshComponent> InSkeletalMeshComponent)
	: SkeletalMesh(InSkeletalMeshComponent->GetSkeletalMeshAsset())
	, SkeletalMeshComponent(InSkeletalMeshComponent)
	, LOD(InSkeletalMeshComponent->GetPredictedLODLevel())
{}
}
