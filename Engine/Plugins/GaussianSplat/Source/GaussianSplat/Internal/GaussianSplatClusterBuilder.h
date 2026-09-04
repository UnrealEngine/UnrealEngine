// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GaussianSplatCluster.h"
#include "GaussianSplatFormats.h"

#define UE_API GAUSSIANSPLAT_API

namespace GaussianSplat
{
#if WITH_EDITORONLY_DATA

	UE_API void BuildClusters(
		const FGaussianSplatFormatFloat& Source,
		int32 NumSplats,
		int32 MaxSplatsPerCluster,
		EGaussianSplatClusterGrouping GroupingMode,
		TArray<FGaussianSplatCluster>& OutClusters
	);

#endif //WITH_EDITORONLY_DATA
}

#undef UE_API
