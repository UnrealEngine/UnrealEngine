// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFTimedTransitionNode.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "UAF/AnimOps/UAFStorePoseAnimOp.h"
#include "UAF/AnimOps/UAFLoadPoseAnimOp.h"
#include "UAF/AnimOps/UAFSwapPoseAnimOp.h"
#include "UAF/AnimOps/UAFExtrapolateTowardsPoseAnimOp.h"
#include "UAF/AnimOpCore/UAFAnimOpTuple.h"

#include "UAFDeadBlendTransitionNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * FUAFDeadBlendTransitionDesc
	 *
	 * Shared data for a dead blend transition.
	 */
	USTRUCT(DisplayName = "Dead Blend Transition")
	struct FUAFDeadBlendTransitionDesc : public FUAFTransitionDesc
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category = Properties)
		float Duration = 0.1f;

		UPROPERTY(EditAnywhere, Category = Properties)
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;
		
		UPROPERTY(EditAnywhere, Category = Properties)
		EUAFTimedTransitionPhaseSync PhaseSync = EUAFTimedTransitionPhaseSync::None;

		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFExtrapolateTowardsSettings ExtrapolationSettings;

		// FUAFTransitionDesc impl
		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const override;
	};

	/**
	 * FUAFDeadBlendTransitionNode
	 *
	 * Instance data for a dead blend transition
	 */
	class FUAFDeadBlendTransitionNode : public FUAFTimedTransitionNode
	{
	public:
		UE_API FUAFDeadBlendTransitionNode(
			FUAFAnimGraphUpdateContext& Context, 
			FUAFAnimNodePtr InSource, 
			FUAFAnimNodePtr InTarget, 
			float InDuration, 
			EAlphaBlendOption InBlendOption,
			EUAFTimedTransitionPhaseSync PhaseSync = EUAFTimedTransitionPhaseSync::None,
			const FUAFExtrapolateTowardsSettings& ExtrapolationSettings = FUAFExtrapolateTowardsSettings());

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		
#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
		int32 UpdateStage = 0;

		FPoseValueBundlePtr PrevSource;
		FPoseValueBundlePtr PrevTarget;
		float PrevDeltaTime = 0.0f;

		FPoseValueBundlePtr CurrSource;
		FPoseValueBundlePtr CurrTarget;
		float CurrDeltaTime = 0.0f;

		TUAFAnimOpTuple<
			FUAFStorePoseAnimOp, 
			FUAFStorePoseAnimOp,
			FUAFLoadPoseAnimOp,
			FUAFLoadPoseAnimOp,
			FUAFBlendTwoAnimOp> PoseRecordOps;

		TUAFAnimOpTuple<
			FUAFLoadPoseAnimOp,
			FUAFLoadPoseAnimOp,
			FUAFLoadPoseAnimOp,
			FUAFLoadPoseAnimOp,
			FUAFExtrapolateTowardsPoseAnimOp, 
			FUAFSwapPoseAnimOp, 
			FUAFBlendTwoAnimOp> PoseExtrapolateOps;
	};
}

#undef UE_API
