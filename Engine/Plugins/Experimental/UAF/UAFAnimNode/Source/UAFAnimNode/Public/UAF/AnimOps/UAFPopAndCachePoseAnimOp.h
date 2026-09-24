// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include "UAFPopAndCachePoseAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// Pops the top entry off the evaluation stack and moves it into the cache under the given CachedPoseName.
	// Ownership transfers to the cache on the evaluator, the pose is no longer on the stack after this op runs.
	// Cached entries live for the current eval pass and can be read back by FUAFPushCachedPoseAnimOp.
	USTRUCT()
	struct FUAFPopAndCachePoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFPopAndCachePoseAnimOp)

		UE_API FUAFPopAndCachePoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;

		UE_API void SetCachedPoseName(const FName InPoseName);
	private:
		// Name to store the cached pose under. The same name is used to read it back later in the eval pass.
		FName CachedPoseName = NAME_None;
	};
}

#undef UE_API
