// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace Nanite
{

struct FResources;
class FClusterFixup;
class FHierarchyFixup;
struct FPage;
class FClusterDAG;
struct FClusterGroupPart;
struct FPackedCluster;

struct FPageFixups
{
	TArray<FClusterFixup>		ClusterFixups;
	TArray<FHierarchyFixup>		HierarchyFixups;
};

void CalculatePageDependenciesAndFixups(
	FResources& Resources,
	TArray<FPageFixups>& PageFixups,
	const TArray<FPage>& Pages,
	const FClusterDAG& ClusterDAG,
	const TArray<FClusterGroupPart>& Parts);

void PerformPageInternalFixup(
	const FResources& Resources,
	const TArray<FPage>& Pages,
	const FClusterDAG& ClusterDAG,
	const TArray<FClusterGroupPart>& Parts,
	uint32 PageIndex,
	TArray<FPackedCluster>& PackedClusters);

void BuildFixupChunkData(TArray<uint8>& OutData, const FPageFixups& PageFixups, uint32 NumClusters);

}
