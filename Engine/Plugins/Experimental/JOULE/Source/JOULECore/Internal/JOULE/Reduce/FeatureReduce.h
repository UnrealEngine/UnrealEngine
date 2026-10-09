// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Reduce/Reduce.h"
#include "JOULECore/Internal/JOULE/Reduce/WorkMesh.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FFeatureReduceStats
	{
		/** Edges collapsed by the final decimation */
		int64 Collapses = 0;
	};

	void FeatureReduce(FWorkMesh& Work, const FReduceOptions& Options, FFeatureReduceStats& OutStats);
}
