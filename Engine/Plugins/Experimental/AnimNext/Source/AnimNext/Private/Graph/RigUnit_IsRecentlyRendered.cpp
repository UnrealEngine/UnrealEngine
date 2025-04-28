// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_IsRecentlyRendered.h"
#include "Components/SkinnedMeshComponent.h"

FRigUnit_IsRecentlyRendered_Execute()
{
	if (const USkinnedMeshComponent* Component = MeshComponent)
	{
		Result = Component->bRecentlyRendered;
	}
	else
	{
		Result = false;
	}
}
