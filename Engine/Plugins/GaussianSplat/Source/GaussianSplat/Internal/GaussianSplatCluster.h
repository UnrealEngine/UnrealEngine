// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FGaussianSplatCluster
{
	FVector3f	BoundsMin;
	uint32		SplatOffset;
	FVector3f	BoundsMax;
	uint32		SplatCount;
};

static_assert(sizeof(FGaussianSplatCluster) == 32, "FGaussianSplatCluster must stay two float4s");
