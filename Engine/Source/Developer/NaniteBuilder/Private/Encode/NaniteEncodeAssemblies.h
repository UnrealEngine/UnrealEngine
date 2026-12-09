// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
