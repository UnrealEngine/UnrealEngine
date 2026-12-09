// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Async/ParallelFor.h"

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
