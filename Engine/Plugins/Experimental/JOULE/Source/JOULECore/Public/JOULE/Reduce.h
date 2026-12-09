// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "JOULE/Optimizer.h"

struct FJOULEConfig;

namespace JOULE
{
	struct FJOULEReduceOutcome
	{
		/** How the reduction ended */
		EOptimizeStatus Status = EOptimizeStatus::Ok;

		/** Stage and reason when Status is not Ok */
		FString Error;

		/** The repaired and reduced mesh in the input's frame, complete only when Status is Ok */
		FJOULEMesh Reduced;

		/** Wall seconds of the repair and reduce stage */
		double WallSeconds = 0.0;
	};

	/** The pipeline's front half on its own: unit normalization, repair and reduce, back to the input frame */
	JOULECORE_API FJOULEReduceOutcome JOULEReduceOnly(const FJOULEMesh& InputMesh, const FJOULEConfig& Config);
}
