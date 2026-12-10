// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
