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
	// Downstream ops that need to mutate the pushed entry will copy lazily via ForceMutable().
	// If no pose with the given name exists, pushes an empty bundle as a fallback.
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
	};
}

#undef UE_API
