// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include "UAFPushCachedPoseAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Reads a cached pose by name and pushes a non-owning immutable reference to it onto the eval stack.
	// The pose must have been cached earlier in the same eval pass with the same name.
	// Downstream ops that need to mutate the pushed entry will copy lazily via GetMutable().
	// If no pose with the given name exists, pushes an empty bundle as a fallback and warns once until the pose is cached again.
	USTRUCT()
	struct FUAFPushCachedPoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFPushCachedPoseAnimOp)

		UE_API FUAFPushCachedPoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		UE_API void SetCachedPoseName(const FName InPoseName);

	private:
		// Name of the cached pose to read back. Must match the name used when caching.
		FName CachedPoseName = NAME_None;

		// Set after warning about a missing cached pose, so a pose that stays missing logs once and not every evaluation
		bool bHasWarnedMissingCachedPose = false;
	};
}

#undef UE_API
