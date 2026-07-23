// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/BlendMask/UAFSkeletonBlendMask.h"

#include "UAFApplyAdditiveAnimOp.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	class FValueBundleStack;
	class FPoseValueBundle;

	USTRUCT()
	struct FUAFApplyAdditiveAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFApplyAdditiveAnimOp)
		
	public:
		UE_API FUAFApplyAdditiveAnimOp();
		
		// FUAFAnimOp impl
		UE_API virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override;
		
		UE_API void SetAdditiveWeight(float InWeight);
		UE_API float GetAdditiveWeight() const;
		UE_API void SetBlendMask(const TObjectPtr<UUAFBlendMask> InBlendMask);
		
	private:
		void BuildPerValueWeights(const FUAFAnimOpValueEvaluator& Evaluator, const FPoseValueBundle& BaseInput, FValueBundleStack& OutPerValueWeights);
		
	private:
		// Optional blend mask for per-bone application of the additive
		UPROPERTY(VisibleAnywhere, Category = Default)
		TObjectPtr<UUAFBlendMask> OptionalBlendMask = nullptr;
		
		// The uniform weight to apply the additive with 
		UPROPERTY(VisibleAnywhere, Category = Default)
		float AdditiveWeight = 1.0f;
	};
}

#undef UE_API
