// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "AnimNode/UAFAnimNode.h"

#include "UAFTransition.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	
/**
 * IUAFTransitionBlendNode
 *
 */
struct IUAFTransition 
{
	static constexpr FAnimNodeInterfaceId InterfaceId = UE::UAF::FConstExprUID::MakeFromString(TEXT("IUAFTransition"));

	virtual TSharedPtr<FUAFAnimNodeInstance> GetSource() = 0;
	virtual TSharedPtr<FUAFAnimNodeInstance> GetTarget() = 0;
	virtual bool IsComplete() = 0;
};
	
/**
 * FUAFTransitionData
 *
 */
USTRUCT()
struct FUAFTransitionData
{
	GENERATED_BODY()
	virtual ~FUAFTransitionData() {};

	virtual TSharedPtr<FUAFAnimNodeInstance> CreateInstance(FUAFAnimNodeUpdateContext& Context, TSharedPtr<FUAFAnimNodeInstance> Source, TSharedPtr<FUAFAnimNodeInstance> Target) const
	{
		ensureMsgf(false, TEXT("FUAFTransition CreateInstance Unimplemented!!"));
		return nullptr;
	};

};

struct FUAFBasicTransitionInstance : public FUAFAnimNodeInstance, public IUAFTransition
{

	FUAFBasicTransitionInstance() = default;
	FUAFBasicTransitionInstance(TSharedPtr<FUAFAnimNodeInstance> InSource, TSharedPtr<FUAFAnimNodeInstance> InTarget, float InDuration, EAlphaBlendOption InBlendOption)
		: Source(InSource),Target(InTarget),Duration(InDuration),BlendOption(InBlendOption)
	{
		TimeRemaining = InDuration;
	}


	// IUAFTransition
	virtual TSharedPtr<FUAFAnimNodeInstance> GetSource() override { return Source; }
	virtual TSharedPtr<FUAFAnimNodeInstance> GetTarget() override { return Target; }
	virtual bool IsComplete() override { return TimeRemaining <=0; }

	// FUAFAnimNodeInstance
	UE_API virtual void Update(FUAFAnimNodeUpdateContext& Context, float DeltaTime) override;
	UE_API virtual void* GetInterface(FAnimNodeInterfaceId Id) override;

	TSharedPtr<FUAFAnimNodeInstance> Source;
	TSharedPtr<FUAFAnimNodeInstance> Target;
	float Duration = 0.1f;
	EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

	float TimeRemaining = 0.0f;
};

/**
 * FBasicUAFTransitionBlendNodeData
 *
 */
USTRUCT(DisplayName = "Basic Transition")
struct FUAFBasicTransitionData : public FUAFTransitionData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = Blending)
	float Duration = 0.1f;

	UPROPERTY(EditAnywhere, Category = Blending)
	EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;

	virtual TSharedPtr<FUAFAnimNodeInstance> CreateInstance(FUAFAnimNodeUpdateContext& Context, TSharedPtr<FUAFAnimNodeInstance> Source, TSharedPtr<FUAFAnimNodeInstance> Target) const override
	{
		if (Duration <= 0)
		{
			return Target;			
		}
		return MakeShared<FUAFBasicTransitionInstance>(Source,Target,Duration,BlendOption);
	};
};

}

#undef UE_API
