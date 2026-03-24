// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AlphaBlend.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodeCore/UAFTransitionNodeData.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"

#include "UAFSimpleTransition.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * FUAFSimpleTransitionData
	 *
	 * Shared data for a simple blend transition.
	 */
	USTRUCT(DisplayName = "Simple Transition")
	struct FUAFSimpleTransitionData : public FUAFTransitionNodeData
	{
		GENERATED_BODY()

		UPROPERTY(EditAnywhere, Category = Blending)
		float Duration = 0.1f;

		UPROPERTY(EditAnywhere, Category = Blending)
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

		// FUAFTransitionNodeData impl
		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr Source, FUAFAnimNodePtr Target) const override;
	};

	/**
	 * FUAFSimpleTransition
	 *
	 * Instance data for a simple blend transition
	 */
	class FUAFSimpleTransition : public FUAFAnimNode, public IUAFTransitionNode, public IUAFTransitionContainerNode 
	{
	public:
		UE_API FUAFSimpleTransition(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget, float InDuration, EAlphaBlendOption InBlendOption);

		// ITransitionInstance impl
		virtual const FUAFAnimNodePtr& GetSource() const override;
		virtual const FUAFAnimNodePtr& GetTarget() const override;
		UE_API virtual FUAFAnimNodePtr ReleaseSource() override;
		UE_API virtual FUAFAnimNodePtr ReleaseTarget() override;
		virtual bool IsComplete() const override;

		// ITransitionContainer impl
		UE_API virtual void NotifyTransitionComplete(const IUAFTransitionNode& TransitionNode) override;

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& GraphContext) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;
		
#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		static constexpr int32 SourceChildIndex = 0;
		static constexpr int32 TargetChildIndex = 1;

		float Duration = 0.1f;
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

		float TimeRemaining = 0.0f;
		bool bNestedTransitionComplete = false;

		FUAFBlendTwoAnimOp BlendAnimOp;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline const FUAFAnimNodePtr& FUAFSimpleTransition::GetSource() const
	{
		return GetChildAt(SourceChildIndex);
	}

	inline const FUAFAnimNodePtr& FUAFSimpleTransition::GetTarget() const
	{
		return GetChildAt(TargetChildIndex);
	}

	inline bool FUAFSimpleTransition::IsComplete() const
	{
		return TimeRemaining <= 0.0f;
	}
}

#undef UE_API
