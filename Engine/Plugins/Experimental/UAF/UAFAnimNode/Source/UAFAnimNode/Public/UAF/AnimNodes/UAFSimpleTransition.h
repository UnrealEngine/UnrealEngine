// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AlphaBlend.h"
#include "UAF/AnimNodeCore/UAFAnimNodeData.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/UAFTransitionNodeData.h"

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
		virtual TSharedPtr<FUAFAnimNode> CreateInstance(FUAFAnimGraphUpdateContext& Context, TSharedPtr<FUAFAnimNode> Source, TSharedPtr<FUAFAnimNode> Target) const override;
	};

	/**
	 * FUAFSimpleTransitionInstance
	 *
	 * Instance data for a simple blend transition
	 */
	class FUAFSimpleTransitionInstance : public FUAFAnimNode, public IUAFTransitionNode
	{
	public:
		FUAFSimpleTransitionInstance() = default;
		FUAFSimpleTransitionInstance(TSharedPtr<FUAFAnimNode> InSource, TSharedPtr<FUAFAnimNode> InTarget, float InDuration, EAlphaBlendOption InBlendOption);

		// ITransitionInstance impl
		virtual TSharedPtr<FUAFAnimNode> GetSource() const override;
		virtual TSharedPtr<FUAFAnimNode> GetTarget() const override;
		virtual bool IsComplete() const override;

		// FUAFAnimNode impl
		UE_API virtual void Update(FUAFAnimGraphUpdateContext& Context, float DeltaTime) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id) override;

	protected:
		TSharedPtr<FUAFAnimNode> Source;
		TSharedPtr<FUAFAnimNode> Target;
		float Duration = 0.1f;
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

		float TimeRemaining = 0.0f;
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline TSharedPtr<FUAFAnimNode> FUAFSimpleTransitionData::CreateInstance(FUAFAnimGraphUpdateContext& Context, TSharedPtr<FUAFAnimNode> Source, TSharedPtr<FUAFAnimNode> Target) const
	{
		if (Duration <= 0.0f)
		{
			return Target;
		}

		return MakeShared<FUAFSimpleTransitionInstance>(Source, Target, Duration, BlendOption);
	}

	inline FUAFSimpleTransitionInstance::FUAFSimpleTransitionInstance(TSharedPtr<FUAFAnimNode> InSource, TSharedPtr<FUAFAnimNode> InTarget, float InDuration, EAlphaBlendOption InBlendOption)
		: Source(InSource)
		, Target(InTarget)
		, Duration(InDuration)
		, BlendOption(InBlendOption)
		, TimeRemaining(InDuration)
	{
	}

	inline TSharedPtr<FUAFAnimNode> FUAFSimpleTransitionInstance::GetSource() const
	{
		return Source;
	}

	inline TSharedPtr<FUAFAnimNode> FUAFSimpleTransitionInstance::GetTarget() const
	{
		return Target;
	}

	inline bool FUAFSimpleTransitionInstance::IsComplete() const
	{
		return TimeRemaining <= 0.0f;
	}
}

#undef UE_API
