// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

namespace Nanite
{

struct FResources;
class FClusterDAG;
struct FPage;
struct FClusterGroupPart;

void EncodeAssemblyData(const FClusterDAG& ClusterDAG, FResources& Resources);
void EncodeAssemblyPartLayout(const FClusterDAG& ClusterDAG, const TArray<FPage>& Pages, const TArray<FClusterGroupPart>& GroupParts, FResources& Resources);

}
