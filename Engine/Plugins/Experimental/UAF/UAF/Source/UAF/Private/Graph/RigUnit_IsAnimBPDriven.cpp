// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_IsAnimBPDriven.h"
#include "Components/SkeletalMeshComponent.h"

FRigUnit_IsAnimBPDriven_Execute()
{
	Result = MeshComponent != nullptr && MeshComponent->bEnableAnimation;
}
