// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NaniteDefinitions.h"
#include "Math/Bounds.h"

struct FMeshNaniteSettings;

namespace Nanite
{

struct FResources;
struct FNaniteMeshDataStats;
class FCluster;
class FClusterDAG;

void BuildRayTracingData(FResources& Resources, TArray<FCluster>& Clusters);

bool Encode(
	FResources& Resources,
	FClusterDAG& ClusterDAG,
	const FMeshNaniteSettings& Settings,
	uint32 NumMeshes,
	uint32* OutTotalGPUSize,
	FNaniteMeshDataStats* OutStats = nullptr
);

}
