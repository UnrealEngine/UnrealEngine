// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"

#include "UAFCachePoseAnimOp.generated.h"

#define UE_API UAFLAYERING_API

namespace UE::UAF::Layering
{
	// A AnimOp that takes the top most entry of the evaluation stack and caches it. 
	// TODO: Caching not implemented yet, so it just pops the topmost entry of the eval stack 
	USTRUCT()
	struct FUAFCachePoseAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFCachePoseAnimOp)
		
		UE_API FUAFCachePoseAnimOp();
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;
	};
}

#undef UE_API
