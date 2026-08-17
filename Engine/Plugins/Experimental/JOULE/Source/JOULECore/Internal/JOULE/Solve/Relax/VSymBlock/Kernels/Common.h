// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Async/ParallelFor.h"
#include <vector>

namespace JOULE
{
	static constexpr int32 GParallelForMinBatchDefault = 256;
	
	template <typename FunctionType>
	static void SolverParallelFor(int32 Num, const FunctionType& Body, int32 BatchOverride = 0)
	{
		ParallelForTemplate(
			TEXT("VSymBlock.PF"), 
			Num,
			BatchOverride > 0 ? BatchOverride : GParallelForMinBatchDefault,
			Body
		);
	}
}
