// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace JOULE
{
	struct FReduceOptions;
	struct FWorkMesh;

	struct FFeatureReduceStats
	{
		/** Edges collapsed by the final decimation */
		int64 Collapses = 0;
	};

	void FeatureReduce(FWorkMesh& Work, const FReduceOptions& Options, FFeatureReduceStats& OutStats);
}
