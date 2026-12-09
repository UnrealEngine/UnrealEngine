// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
