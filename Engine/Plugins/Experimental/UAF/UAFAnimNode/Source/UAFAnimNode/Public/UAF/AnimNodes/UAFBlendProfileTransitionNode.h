// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFSimpleTransitionNode.h"
#include "UAF/AnimOps/UAFBlendTwoPerValueAnimOp.h"

#include "UAFBlendProfileTransitionNode.generated.h"

#define UE_API UAFANIMNODE_API

class UUAFBlendProfile;

namespace UE::UAF
{
	/**
	 * FUAFBlendProfileTransitionDesc
	 *
	 * Shared data for a blend profile transition.
	 *
	 * Represents a simple cross-fade blend between a source and target input where the blend times can be adjusted on a per-bone basis.
	 */
	USTRUCT(DisplayName = "Blend Profile Transition")
	struct FUAFBlendProfileTransitionDesc : public FUAFSimpleTransitionDesc
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<UUAFBlendProfile> BlendProfile;

		// FUAFTransitionNodeData impl
		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const override;
	};

	class FUAFBlendProfileTransitionNode : public FUAFTimedTransitionNode
	{
	public:
		FUAFBlendProfileTransitionNode() = delete;
		UE_API FUAFBlendProfileTransitionNode(
			FUAFAnimGraphUpdateContext& Context,
			FUAFAnimNodePtr InSource,
			FUAFAnimNodePtr InTarget,
			TNonNullPtr<UUAFBlendProfile> InBlendProfile,
			float InBaseDuration,
			EAlphaBlendOption InBlendOption);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
		
	protected:
		FUAFBlendTwoPerValueAnimOp BlendAnimOp;
	};
}

#undef UE_API